"""The small part of SDL3 Spark Play uses, through ctypes (the image ships the SDL3 library but
not its headers). Values are from SDL3's public headers."""

import ctypes as C

_lib = None


def lib():
    global _lib
    if _lib is None:
        _lib = C.CDLL("libSDL3.so.0")
        _bind(_lib)
    return _lib


INIT_AUDIO, INIT_VIDEO, INIT_GAMEPAD = 0x10, 0x20, 0x2000
WINDOW_RESIZABLE, WINDOW_HIGH_PIXEL_DENSITY = 0x20, 0x2000
PIXELFORMAT_XRGB8888 = 0x16161804
TEXTUREACCESS_STREAMING = 1
SCALEMODE_NEAREST = 0
BLENDMODE_BLEND = 1
AUDIO_S16LE = 0x8010
AUDIO_DEVICE_DEFAULT_PLAYBACK = 0xFFFFFFFF

EVENT_QUIT = 0x100
EVENT_WINDOW_RESIZED = 0x206
EVENT_WINDOW_FOCUS_GAINED = 0x20E
EVENT_WINDOW_FOCUS_LOST = 0x20F
EVENT_WINDOW_CLOSE_REQUESTED = 0x210
EVENT_KEY_DOWN, EVENT_KEY_UP = 0x300, 0x301
EVENT_GAMEPAD_AXIS_MOTION = 0x650
EVENT_GAMEPAD_BUTTON_DOWN, EVENT_GAMEPAD_BUTTON_UP = 0x651, 0x652
EVENT_GAMEPAD_ADDED, EVENT_GAMEPAD_REMOVED = 0x653, 0x654

KMOD_SHIFT, KMOD_CTRL, KMOD_ALT = 0x0003, 0x00C0, 0x0300

# scancodes (layout independent)
SC = {
    "a": 4, "b": 5, "c": 6, "d": 7, "e": 8, "f": 9, "g": 10, "h": 11, "i": 12, "j": 13,
    "k": 14, "l": 15, "m": 16, "n": 17, "o": 18, "p": 19, "q": 20, "r": 21, "s": 22, "t": 23,
    "u": 24, "v": 25, "w": 26, "x": 27, "y": 28, "z": 29,
    "return": 40, "escape": 41, "backspace": 42, "tab": 43, "space": 44,
    "f1": 58, "f2": 59, "f3": 60, "f4": 61, "f5": 62, "f6": 63, "f7": 64, "f8": 65,
    "f9": 66, "f10": 67, "f11": 68, "f12": 69,
    "right": 79, "left": 80, "down": 81, "up": 82,
    "lctrl": 224, "lshift": 225, "lalt": 226, "rctrl": 228, "rshift": 229, "ralt": 230,
}
SC_NAME = {v: k for k, v in SC.items()}

# gamepad buttons and axes
PAD_SOUTH, PAD_EAST, PAD_WEST, PAD_NORTH = 0, 1, 2, 3
PAD_BACK, PAD_GUIDE, PAD_START = 4, 5, 6
PAD_LSHOULDER, PAD_RSHOULDER = 9, 10
PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT = 11, 12, 13, 14
AXIS_LEFTX, AXIS_LEFTY, AXIS_LTRIGGER, AXIS_RTRIGGER = 0, 1, 4, 5


class FRect(C.Structure):
    _fields_ = [("x", C.c_float), ("y", C.c_float), ("w", C.c_float), ("h", C.c_float)]


class AudioSpec(C.Structure):
    _fields_ = [("format", C.c_int), ("channels", C.c_int), ("freq", C.c_int)]


class Event(C.Union):
    _fields_ = [("raw", C.c_uint8 * 128), ("type", C.c_uint32)]

    def u32(self, off):
        return int.from_bytes(bytes(self.raw[off:off + 4]), "little")

    def i32(self, off):
        return int.from_bytes(bytes(self.raw[off:off + 4]), "little", signed=True)

    def u16(self, off):
        return int.from_bytes(bytes(self.raw[off:off + 2]), "little")

    def i16(self, off):
        return int.from_bytes(bytes(self.raw[off:off + 2]), "little", signed=True)

    def u8(self, off):
        return self.raw[off]

    # SDL_KeyboardEvent: windowID@16 which@20 scancode@24 key@28 mod@32 raw@34 down@36 repeat@37
    # SDL_WindowEvent: windowID@16 data1@20 data2@24
    # SDL_GamepadButtonEvent: which@16 button@20 down@21
    # SDL_GamepadAxisEvent: which@16 axis@20 value@24
    # SDL_GamepadDeviceEvent: which@16


P = C.c_void_p


def _bind(L):
    def f(name, res, *args):
        fn = getattr(L, name)
        fn.restype = res
        fn.argtypes = list(args)

    f("SDL_GetError", C.c_char_p)
    f("SDL_SetHint", C.c_bool, C.c_char_p, C.c_char_p)
    f("SDL_SetAppMetadata", C.c_bool, C.c_char_p, C.c_char_p, C.c_char_p)
    f("SDL_Init", C.c_bool, C.c_uint32)
    f("SDL_Quit", None)
    f("SDL_CreateWindow", P, C.c_char_p, C.c_int, C.c_int, C.c_uint64)
    f("SDL_DestroyWindow", None, P)
    f("SDL_GetWindowID", C.c_uint32, P)
    f("SDL_SetWindowTitle", C.c_bool, P, C.c_char_p)
    f("SDL_SetWindowFullscreen", C.c_bool, P, C.c_bool)
    f("SDL_GetWindowFlags", C.c_uint64, P)
    f("SDL_SetWindowMinimumSize", C.c_bool, P, C.c_int, C.c_int)
    f("SDL_SetWindowPosition", C.c_bool, P, C.c_int, C.c_int)
    f("SDL_RaiseWindow", C.c_bool, P)
    f("SDL_CreateRenderer", P, P, C.c_char_p)
    f("SDL_DestroyRenderer", None, P)
    f("SDL_SetRenderVSync", C.c_bool, P, C.c_int)
    f("SDL_CreateTexture", P, P, C.c_uint32, C.c_int, C.c_int, C.c_int)
    f("SDL_DestroyTexture", None, P)
    f("SDL_SetTextureScaleMode", C.c_bool, P, C.c_int)
    f("SDL_UpdateTexture", C.c_bool, P, P, P, C.c_int)
    f("SDL_SetRenderDrawColor", C.c_bool, P, C.c_uint8, C.c_uint8, C.c_uint8, C.c_uint8)
    f("SDL_SetRenderDrawBlendMode", C.c_bool, P, C.c_uint32)
    f("SDL_RenderClear", C.c_bool, P)
    f("SDL_RenderTexture", C.c_bool, P, P, P, C.POINTER(FRect))
    f("SDL_RenderFillRect", C.c_bool, P, C.POINTER(FRect))
    f("SDL_RenderPresent", C.c_bool, P)
    f("SDL_GetRenderOutputSize", C.c_bool, P, C.POINTER(C.c_int), C.POINTER(C.c_int))
    f("SDL_SetRenderScale", C.c_bool, P, C.c_float, C.c_float)
    f("SDL_RenderDebugText", C.c_bool, P, C.c_float, C.c_float, C.c_char_p)
    f("SDL_RenderReadPixels", P, P, P)
    f("SDL_PollEvent", C.c_bool, C.POINTER(Event))
    f("SDL_OpenGamepad", P, C.c_uint32)
    f("SDL_CloseGamepad", None, P)
    f("SDL_GetGamepadName", C.c_char_p, P)
    f("SDL_HasGamepad", C.c_bool)
    f("SDL_OpenAudioDeviceStream", P, C.c_uint32, C.POINTER(AudioSpec), P, P)
    f("SDL_ResumeAudioStreamDevice", C.c_bool, P)
    f("SDL_PutAudioStreamData", C.c_bool, P, P, C.c_int)
    f("SDL_GetAudioStreamQueued", C.c_int, P)
    f("SDL_ClearAudioStream", C.c_bool, P)
    f("SDL_DestroyAudioStream", None, P)
    f("SDL_GetPerformanceCounter", C.c_uint64)
    f("SDL_GetPerformanceFrequency", C.c_uint64)
    f("SDL_DelayPrecise", None, C.c_uint64)


def error() -> str:
    msg = lib().SDL_GetError()
    return msg.decode("utf-8", "replace") if msg else "unknown SDL error"
