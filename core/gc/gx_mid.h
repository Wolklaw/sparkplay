/* Smooth motion for a game that draws 30 pictures a second on a 60 Hz screen: between each
 * picture and the one before it goes another, drawn halfway. Part of gx_gl.c.
 *
 * While a picture is drawn, its vertices, batches and EFB copies are kept (a list of rops).
 * When it's copied out for the screen, and the one before was kept too, everything is drawn
 * a second time with the 3D vertices moved halfway back to where they were:
 *
 * - What stands still in the world only moves on the screen because the camera does. The
 *   camera's two places (tp_enh.c finds them) give one matrix that takes a vertex halfway
 *   back, and everything gets it unless it's known to have moved. Surfaces lying on each
 *   other stay that way, since they go through the same matrix.
 * - What moved is found by its draw command: the same display list, or the same kind of
 *   draw, in both pictures, at the nearest place. Its vertices go halfway to where they were.
 * - Anything flat (the heads-up display, menus, effects over the picture) stays as it is.
 *
 * When the camera jumps there's nothing to put between, and the picture is shown twice. */

#define MID_OPS 1024
#define MID_DRAWS 40000
#define MID_POS (1u << 20)
#define MID_FAR 200.0f                  /* in a thirtieth of a second, as far as anything goes */

struct seg { u8 *vb; u32 *ib; struct batch *b; u32 vb_n, ib_n; int nb, noms; };
struct rop { int copy; union { struct seg s; struct cop c; } u; };
struct rdraw { u32 key, pos, n, stride; u8 *v; int other; s32 next; };   /* other: not through the world's lens */
struct rframe {
    struct rdraw *d; u32 nd;
    float (*pos)[4]; u32 np;            /* clip-space places, as drawn */
    s32 head[4096];
    float V[12], P[6];                  /* the camera and the lens */
    int cam, ok;
};
struct mid {
    int on, rec, cur;                   /* rec: the picture being drawn is being kept */
    u32 frame;
    struct rop *op; int nop;
    struct rframe fr[2];
};

static void mid_rewind(struct gxgl *l) {
    struct mid *m = l->mid;
    l->vb = l->vb0; l->ib = l->ib0; l->b = l->b0;
    m->nop = 0;
    m->fr[m->cur].nd = m->fr[m->cur].np = 0;
    m->fr[m->cur].cam = m->fr[m->cur].ok = 0;
}

/* Give up on the pictures kept so far */
static void mid_drop(struct gxgl *l) {
    struct mid *m = l->mid;
    if (!m) return;
    mid_rewind(l);
    m->fr[0].ok = m->fr[1].ok = 0;
    m->rec = 0;
    for (int i = 0; i < NXFB; i++) l->xf[i].mid = 0;
}

/* The batches just drawn are kept, and new ones go after them. 0 if there's no room. */
static int mid_push(struct gxgl *l) {
    struct mid *m = l->mid;
    if (m->nop >= MID_OPS - 1) return 0;
    struct rop *o = &m->op[m->nop++];
    o->copy = 0;
    o->u.s = (struct seg){ l->vb, l->ib, l->b, l->vb_n, l->ib_n, l->nb, l->noms };
    l->vb += (l->vb_n + 63) & ~63u;
    l->ib += l->ib_n;
    l->b += l->nb;
    return 1;
}

static void mid_copy(struct gxgl *l, const struct cop *c) {
    struct mid *m = l->mid;
    if (!m || !m->rec) return;
    if (m->nop >= MID_OPS) { mid_drop(l); return; }
    m->op[m->nop].copy = 1;
    m->op[m->nop++].u.c = *c;
}

static u32 mix(u32 h, u32 v) { h = (h ^ v) * 0x9E3779B1u; return h ^ h >> 15; }

/* A draw that's just been finished */
static void mid_note(gc *g, struct gxgl *l) {
    struct mid *m = l->mid;
    const struct gx_state *x = &g->gx;
    struct rframe *fr = &m->fr[m->cur];
    u32 n = l->vcount;
    if (x->xfreg[0x26] || l->cur.F[F_VPS][0] != g->half_w || !n) return;
    if (fr->nd >= MID_DRAWS || fr->np + n > MID_POS) { m->rec = 0; return; }    /* gl_exec drops the rest */
    if (!fr->cam) {
        if (!tp_enh_view(g, fr->V)) return;
        memcpy(fr->P, &x->xfreg[0x20], 24);
        fr->cam = 1;
    }
    struct rdraw *d = &fr->d[fr->nd++];
    u32 k = mix(l->op, n);
    if (g->dl_addr) k = mix(mix(k, g->dl_addr), g->dl_draw);
    else {
        k = mix(k, (u32)(size_t)l->cur.p);
        for (int i = 0; i < 8; i++) if (l->cur.mapmask >> i & 1) k = mix(k, l->cur.tex[i]);
    }
    d->key = k;
    d->n = n; d->pos = fr->np; d->stride = l->vstride;
    d->v = l->vb + l->vfirst * l->vstride;
    d->other = memcmp(fr->P, &x->xfreg[0x20], 24) != 0;
    for (u32 i = 0; i < n; i++) memcpy(fr->pos[fr->np + i], d->v + i * l->vstride, 16);
    fr->np += n;
}

/* ── the camera ── */

static void mmul(double o[16], const double a[16], const double b[16]) {
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {
        double s = 0;
        for (int k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j];
        o[i * 4 + j] = s;
    }
}

static int minv(double o[16], const double in[16]) {
    double a[4][8];
    for (int i = 0; i < 4; i++) for (int j = 0; j < 8; j++) a[i][j] = j < 4 ? in[i * 4 + j] : j - 4 == i;
    for (int c = 0; c < 4; c++) {
        int p = c;
        for (int r = c + 1; r < 4; r++) if (fabs(a[r][c]) > fabs(a[p][c])) p = r;
        if (!(fabs(a[p][c]) > 1e-12)) return 0;
        for (int j = 0; j < 8; j++) { double t = a[c][j]; a[c][j] = a[p][j]; a[p][j] = t; }
        double q = 1 / a[c][c];
        for (int j = 0; j < 8; j++) a[c][j] *= q;
        for (int r = 0; r < 4; r++) if (r != c) { double t = a[r][c]; for (int j = 0; j < 8; j++) a[r][j] -= t * a[c][j]; }
    }
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) o[i * 4 + j] = a[i][j + 4];
    return 1;
}

static void lens(double o[16], const float p[6]) {
    double m[16] = { p[0], 0, p[1], 0, 0, p[2], p[3], 0, 0, 0, p[4], p[5], 0, 0, -1, 0 };
    memcpy(o, m, sizeof m);
}
static void view(double o[16], const float v[12]) {
    for (int i = 0; i < 12; i++) o[i] = v[i];
    o[12] = o[13] = o[14] = 0; o[15] = 1;
}

/* K: where a clip-space place in this picture was in the last one. 0 if the camera jumped. */
static int mid_camera(const struct rframe *a, const struct rframe *b, double K[16]) {
    double v0[16], v1[16], i0[16], i1[16], p0[16], p1[16], pi[16], t[16], d[16];
    view(v0, a->V); view(v1, b->V);
    lens(p0, a->P); lens(p1, b->P);
    if (!minv(i0, v0) || !minv(i1, v1) || !minv(pi, p1)) return 0;
    mmul(d, v0, i1);
    double turn = (d[0] + d[5] + d[10] - 1) / 2, far = 0;
    for (int i = 0; i < 3; i++) far += (i0[i * 4 + 3] - i1[i * 4 + 3]) * (i0[i * 4 + 3] - i1[i * 4 + 3]);
    if (!(turn > 0.906) || !(far < 400.0 * 400.0)) return 0;         /* 25 degrees */
    if (fabsf(a->P[2] / b->P[2] - 1) > 0.15f) return 0;
    mmul(t, d, pi);
    mmul(K, p0, t);
    return 1;
}

/* ── halfway ── */

static inline void xform(float o[4], const float m[16], const float v[4]) {
    for (int i = 0; i < 4; i++) o[i] = m[i * 4] * v[0] + m[i * 4 + 1] * v[1] + m[i * 4 + 2] * v[2] + m[i * 4 + 3] * v[3];
}
/* how far apart two clip-space places are in the world */
static inline float apart(const float a[4], const float b[4], const float p[6]) {
    float w = a[3] - b[3], x = (a[0] - b[0] + p[1] * w) / p[0], y = (a[1] - b[1] + p[3] * w) / p[2];
    return x * x + y * y + w * w;
}

static void mid_move(struct gxgl *l, struct rframe *a, struct rframe *b, const double Kd[16]) {
    float K[16], H[16];
    const float I[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    for (int i = 0; i < 16; i++) { K[i] = (float)Kd[i]; H[i] = (float)((Kd[i] + (double)I[i]) / 2); }
    for (int i = 0; i < 4096; i++) a->head[i] = -1;
    for (s32 i = (s32)a->nd - 1; i >= 0; i--) { s32 *h = &a->head[a->d[i].key & 4095]; a->d[i].next = *h; *h = i; }
    for (u32 i = 0; i < b->nd; i++) {
        struct rdraw *d = &b->d[i];
        const float (*p)[4] = (const float (*)[4])b->pos + d->pos, (*q)[4] = NULL;
        const float *M = d->other ? I : K;
        float was[4], best = MID_FAR * MID_FAR;
        s32 *at = NULL;
        int looked = 0;
        xform(was, M, p[0]);
        for (s32 *h = &a->head[d->key & 4095]; *h >= 0 && looked < 96; h = &a->d[*h].next) {
            struct rdraw *e = &a->d[*h];
            if (e->key != d->key || e->n != d->n || e->other != d->other) continue;
            looked++;
            float s = apart(was, a->pos[e->pos], a->P);
            if (s < best) { best = s; at = h; }
            if (s < 0.01f) break;
        }
        int moved = 0;
        if (at) {
            struct rdraw *e = &a->d[*at];
            *at = e->next;
            q = (const float (*)[4])a->pos + e->pos;
            u32 step = d->n > 8 ? d->n / 8 : 1;
            for (u32 k = 0; k < d->n; k += step) {
                xform(was, M, p[k]);
                float s = apart(was, q[k], a->P), tol = 0.05f + 1e-5f * fabsf(was[3]);
                if (s > MID_FAR * MID_FAR) { moved = 0; q = NULL; break; }
                if (s > tol * tol) moved = 1;
            }
        }
        if (!at || !q) l->st_mid[2]++;
        if (moved) {
            l->st_mid[3]++;
            for (u32 k = 0; k < d->n; k++) {
                float o[4] = { (p[k][0] + q[k][0]) * 0.5f, (p[k][1] + q[k][1]) * 0.5f, (p[k][2] + q[k][2]) * 0.5f, (p[k][3] + q[k][3]) * 0.5f };
                memcpy(d->v + k * d->stride, o, 16);
            }
        } else if (!d->other) {
            for (u32 k = 0; k < d->n; k++) { float o[4]; xform(o, H, p[k]); memcpy(d->v + k * d->stride, o, 16); }
        }
    }
}

/* Draws the picture again; x: where it goes */
static void mid_replay(struct gxgl *l, struct xfb *x, const struct cop *last) {
    struct mid *m = l->mid;
    struct glfn *f = &l->f;
    for (int i = 0; i < m->nop; i++) {
        struct rop *o = &m->op[i];
        if (o->copy) {
            struct cop *c = &o->u.c;
            resolve(l, c->sx - 1, c->sy - 1, c->w + 3, c->h + 3, c->depth);
            if (c->c) {
                target_size(l, &c->c->tex2, &c->c->fbo2, &c->c->tw2, &c->c->th2, c->ow * l->scale, c->oh * l->scale);
                copy_tex(l, c, c->c->fbo2);
                c->c->mid = m->frame;
            }
            copy_clear(l, c);
            continue;
        }
        struct seg *s = &o->u.s;
        for (int k = 0; k < NCOPY; k++) {               /* pictures of the picture: this one's */
            struct cpy *c = &l->cp[k];
            if (!c->tex2 || m->frame - c->mid > 1) continue;
            for (int j = 0; j < s->nb; j++) for (int t = 0; t < 8; t++) if ((s->b[j].s.mapmask >> t & 1) && s->b[j].s.tex[t] == c->tex) s->b[j].s.tex[t] = c->tex2;
        }
        if (s->noms) f->Disable(GL_MULTISAMPLE);
        draw_list(l, s->vb, s->vb_n, s->ib, s->ib_n, s->b, s->nb);
        if (s->noms) f->Enable(GL_MULTISAMPLE);
    }
    resolve(l, last->sx - 1, last->sy - 1, last->w + 3, last->h + 3, 0);
    target_size(l, &x->tex2, &x->fbo2, &x->tw2, &x->th2, x->tw, x->th);
    copy_xfb(l, last, x->fbo2);
    copy_clear(l, last);
}

/* A picture has gone to the screen's memory, and the EFB has been cleared */
static void mid_frame(struct gxgl *l, struct xfb *x, const struct cop *last) {
    struct mid *m = l->mid;
    if (!m) return;
    struct rframe *b = &m->fr[m->cur], *a = &m->fr[m->cur ^ 1];
    if (x) x->mid = 0;
    if (!m->on) { if (m->rec) mid_drop(l); return; }
    m->frame++;
    int good = m->rec && b->cam && x && last->clear && last->cu && last->zu;
    if (good && a->ok) {
        double K[16];
        if (mid_camera(a, b, K)) {
            mid_move(l, a, b, K);
            mid_replay(l, x, last);
            x->mid = 1;
            l->st_mid[0]++;
        } else l->st_mid[1]++;
    }
    b->ok = good;
    m->cur ^= 1;
    mid_rewind(l);
    m->rec = last->clear && last->cu && last->zu;
}

int gx_gl_set_interp(gc *g, int on) {
    struct gxgl *l = G(g);
    if (!l) return 0;
    if (on && !l->mid) {
        struct mid *m = calloc(1, sizeof *m);
        if (!m) return 0;
        l->mid = m;
        m->op = malloc(sizeof *m->op * MID_OPS);
        int bad = !m->op;
        for (int i = 0; i < 2; i++) {
            m->fr[i].d = malloc(sizeof *m->fr[i].d * MID_DRAWS);
            m->fr[i].pos = malloc(sizeof *m->fr[i].pos * MID_POS);
            bad |= !m->fr[i].d || !m->fr[i].pos;
        }
        if (bad) { mid_free(l); return 0; }
    }
    if (l->mid) l->mid->on = on != 0;
    if (!on) for (int i = 0; i < NXFB; i++) l->xf[i].mid = 0;
    return on != 0;
}

static void mid_free(struct gxgl *l) {
    struct mid *m = l->mid;
    if (!m) return;
    for (int i = 0; i < 2; i++) { free(m->fr[i].d); free(m->fr[i].pos); }
    free(m->op);
    free(m);
    l->mid = NULL;
}

/* Once a field, with the picture the screen shows: the first field of a picture that lasts
 * longer than one gets the one in between */
void gx_gl_field(gc *g) {
    struct gxgl *l = G(g);
    int y;
    struct xfb *c = xfb_for(g, g->vi_addr, &y);
    if (!c) { l->mid_show = 0; return; }
    if (c->used != l->fld_used) { l->fld_last = l->fld_n; l->fld_n = 0; l->fld_used = c->used; }
    l->mid_show = c->mid && l->fld_n == 0 && l->fld_last > 1;
    l->fld_n++;
}
