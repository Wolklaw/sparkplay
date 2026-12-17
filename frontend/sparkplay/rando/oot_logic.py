"""Ocarina of Time: everything there is to find, and what it takes to get to it. rules.py says how
it's written.

What the running game calls a place: "c" is a chest, "i" something lying about, each with its
scene and its own number there; "g" is something that's given, with the scene, sometimes who by,
and the row of the game's table; "s" is a Gold Skulltula's token, as the save counts them; "d" is a Business Scrub and "w" a cow,
with where it stands; "p" is one of a shop's shelves (the bazaar's are the Market's, and from 8 Kakariko's); "x" is something we look out for ourselves (oot_run.py).

Where it can be done several ways, what's asked for is what the game itself would have you use."""

TEXT = """
= blast   | Bombs or hammer
= hook    | adult and Hookshot
= long    | adult and Hookshot(2)
= bow     | adult and Bow
= hammer  | adult and Megaton_Hammer
= hover   | adult and Hover_Boots
= iron    | adult and Iron_Boots
= silver  | adult and Strength(2)
= gold    | adult and Strength(3)
= sling   | child and Slingshot
= boom    | child and Boomerang
= sword   | adult or Kokiri_Sword
= din     | Dins_Fire and Magic
= burn    | bow and Fire_Arrows and Magic
= fire    | din or burn
= lens    | Lens_of_Truth and Magic
= mirror  | adult and Mirror_Shield
= diver   | iron and Zora_Tunic
= bottle  | Bottle or Bottle_of_Milk or Letter_Delivered
= stones  | Kokiris_Emerald and Gorons_Ruby and Zoras_Sapphire
= lullaby | Ocarina and Zeldas_Lullaby
= epona   | Ocarina and Eponas_Song
= saria   | Ocarina and Sarias_Song
= sun     | Ocarina and Suns_Song
= time    | Ocarina and Song_of_Time
= storms  | Ocarina and Song_of_Storms
= requiem | Ocarina and Requiem_of_Spirit
= bolero  | Ocarina and Bolero_of_Fire
= hidden  | Stone_of_Agony

@ Start
> Kokiri Forest | child
> Sacred Meadow | Ocarina and Minuet_of_Forest
> Crater Center | bolero
> Lake Hylia | Ocarina and Serenade_of_Water
> Desert Colossus | requiem
> Graveyard Ledge | Ocarina and Nocturne_of_Shadow
> Temple of Time | Ocarina and Prelude_of_Light

@ Kokiri Forest
* Kokiri Sword Chest | c 55 00 | Kokiri Sword | child
* Mido's Chest 1 | c 28 00 | Blue Rupee
* Mido's Chest 2 | c 28 01 | Blue Rupee
* Mido's Chest 3 | c 28 02 | Green Rupee
* Mido's Chest 4 | c 28 03 | Recovery Heart
* Kokiri Forest Storms Grotto | c 3E 0C | Blue Rupee | storms and hidden
* Kokiri Forest Soil Skulltula | s 0C 01 | Gold Skulltula Token | child and bottle | skull outside
* Kokiri Forest House of Twins Skulltula | s 0C 04 | Gold Skulltula Token | hook | skull outside
* Link's House Cow | w 34 FFAD | Blue Rupee | adult and epona and Malons_Race | cow
* Kokiri Shop Shelf 1 | p 2D 00 | Blue Rupee |  | shop
* Kokiri Shop Shelf 2 | p 2D 01 | Deku Nuts (5) |  | shop
* Kokiri Shop Shelf 3 | p 2D 02 | Deku Nuts (10) |  | shop
* Kokiri Shop Shelf 4 | p 2D 03 | Deku Stick |  | shop
* Kokiri Shop Shelf 5 | p 2D 04 | Deku Seeds (30) |  | shop more
* Kokiri Shop Shelf 6 | p 2D 05 | Arrows (10) |  | shop more
* Kokiri Shop Shelf 7 | p 2D 06 | Arrows (30) |  | shop more
* Kokiri Shop Shelf 8 | p 2D 07 | Recovery Heart |  | shop more
> Lost Woods
> Deku Tree | child and (open_forest or Kokiri_Sword)
> Forest Bridge | adult or open_forest or Deku_Clear

@ Forest Bridge
* Saria's Gift | x Saria's Gift | Ocarina | child and (open_forest or Deku_Clear)
* Kokiri Forest House Wall Skulltula | s 0C 02 | Gold Skulltula Token | child | skull outside
> Kokiri Forest
> Hyrule Field

@ Lost Woods
* Lost Woods Skull Kid | g 5B 3E | Piece of Heart | child and saria
* Lost Woods Memory Game | g 5B 76 | Piece of Heart | child and Ocarina
* Lost Woods Target | g 5B 60 | Slingshot | sling
* Lost Woods Bridge Scrub | g 5B 77 | Deku Stick Upgrade | child
* Deku Theater Skull Mask | g 3E 1A2 77 | Deku Stick Upgrade | child and Met_Zelda
* Deku Theater Mask of Truth | g 3E 1A2 79 | Deku Nut Upgrade | child and Met_Zelda and stones | junk
* Lost Woods Grotto | c 3E 14 | Blue Rupee | blast
* Lost Woods Scrub Grotto | g 3E 11A 79 | Deku Nut Upgrade | blast and (child or saria)
* Lost Woods Bridge Soil Skulltula | s 0D 01 | Gold Skulltula Token | child and bottle | skull outside
* Lost Woods Theater Soil Skulltula | s 0D 02 | Gold Skulltula Token | child and bottle | skull outside
* Lost Woods Theater Cliff Skulltula | s 0D 04 | Gold Skulltula Token | adult and Beans | skull outside
* Lost Woods Theater Scrub 1 | d 5B 28D | Deku Nuts (5) | child | scrub
* Lost Woods Theater Scrub 2 | d 5B 1BB | Deku Stick | child | scrub
* Lost Woods Scrub Grotto Front Scrub | d 3E 2AC F5 | Arrows (30) | blast and (child or saria) | scrub
> Kokiri Forest
> Sacred Meadow | child or saria
> Goron City | blast
> Zora's River | Scale or iron

@ Sacred Meadow
* Wolfos Grotto | c 3E 11 | Purple Rupee | blast and hidden
* Saria's Song | x Saria's Song | Saria's Song | child and Met_Zelda and Ocarina | song
* Sheik in the Forest | x Sheik in the Forest | Minuet of Forest | adult | song
* Sacred Meadow Skulltula | s 0D 08 | Gold Skulltula Token | hook | skull outside
* Sacred Meadow Storms Grotto Scrub 1 | d 3E 93A EE | Blue Rupee | storms and hidden | scrub
* Sacred Meadow Storms Grotto Scrub 2 | d 3E 99F EE | Blue Rupee | storms and hidden | scrub
> Lost Woods
> Forest Temple | hook

@ Hyrule Field
* Hyrule Field Southeast Grotto | c 3E 02 | Blue Rupee | blast
* Hyrule Field Open Grotto | c 3E 03 | Blue Rupee
* Hyrule Field Market Grotto | c 3E 00 | Blue Rupee | blast
* Hyrule Field Tektite Grotto | i 3E 01 | Piece of Heart | blast and hidden and (Scale(2) or iron)
* Hyrule Field Scrub Grotto | g 3E 11A 3E | Piece of Heart | blast and hidden
* Hyrule Field Moat | g 51 0C | Ocarina | child and stones
* Song from the Ocarina of Time | x Song of Time | Song of Time | child and stones | song
* Hyrule Field Cow Grotto Skulltula | s 0A 01 | Gold Skulltula Token | hidden and (boom and din and Bombs or hammer and hook and fire) | skull outside
* Hyrule Field Cow Grotto Cow | w 3E D9D | Blue Rupee | epona and hidden and (child and din and Bombs or hammer and fire) | cow
* Hyrule Field Kakariko Grotto Skulltula | s 0A 02 | Gold Skulltula Token | hidden and blast and (boom or hook) | skull outside
> Forest Bridge
> Market
> Lon Lon Ranch
> Kakariko
> Zora's River Front
> Lake Hylia
> Gerudo Valley

@ Market
* Market Shooting Gallery | g 42 60 | Slingshot | child
* Bombchu Bowling Bomb Bag | g 4B 34 | Bombs | child and Bombs
* Bombchu Bowling Heart | g 4B 3E | Piece of Heart | child and Bombs
* Treasure Chest Game | c 10 0A | Piece of Heart | child and lens
* Lost Dog | g 35 3E | Piece of Heart | child
* Ten Big Poes | g 4D 0F | Bottle | adult and bottle and bow and epona | junk
* Market Guard House Skulltula | s 0E 08 | Gold Skulltula Token | child | skull outside
* Market Bazaar Shelf 1 | p 2C 00 | Blue Rupee | child | shop
* Market Bazaar Shelf 2 | p 2C 01 | Bombs (5) | child | shop
* Market Bazaar Shelf 3 | p 2C 02 | Deku Nuts (5) | child | shop
* Market Bazaar Shelf 4 | p 2C 03 | Recovery Heart | child | shop
* Market Bazaar Shelf 5 | p 2C 04 | Arrows (10) | child | shop more
* Market Bazaar Shelf 6 | p 2C 05 | Arrows (10) | child | shop more
* Market Bazaar Shelf 7 | p 2C 06 | Deku Stick | child | shop more
* Market Bazaar Shelf 8 | p 2C 07 | Arrows (30) | child | shop more
* Market Potion Shop Shelf 1 | p 31 00 | Blue Rupee | child | shop
* Market Potion Shop Shelf 2 | p 31 01 | Blue Rupee | child and Wallet(2) | shop
* Market Potion Shop Shelf 3 | p 31 02 | Blue Rupee | child | shop
* Market Potion Shop Shelf 4 | p 31 03 | Blue Rupee | child | shop
* Market Potion Shop Shelf 5 | p 31 04 | Deku Nuts (5) | child | shop more
* Market Potion Shop Shelf 6 | p 31 05 | Blue Rupee | child | shop more
* Market Potion Shop Shelf 7 | p 31 06 | Blue Rupee | child | shop more
* Market Potion Shop Shelf 8 | p 31 07 | Blue Rupee | child and Wallet | shop more
* Bombchu Shop Shelf 1 | p 32 00 | Bombchus (5) | child and Dodongo_Clear and Wallet | shop
* Bombchu Shop Shelf 2 | p 32 01 | Bombchus (5) | child and Dodongo_Clear and Wallet | shop
* Bombchu Shop Shelf 3 | p 32 02 | Bombchus (5) | child and Dodongo_Clear and Wallet | shop
* Bombchu Shop Shelf 4 | p 32 03 | Bombchus (5) | child and Dodongo_Clear and Wallet | shop
* Bombchu Shop Shelf 5 | p 32 04 | Bombchus (5) | child and Dodongo_Clear and Wallet | shop more
* Bombchu Shop Shelf 6 | p 32 05 | Bombchus (5) | child and Dodongo_Clear and Wallet | shop more
* Bombchu Shop Shelf 7 | p 32 06 | Bombchus (5) | child and Dodongo_Clear and Wallet | shop more
* Bombchu Shop Shelf 8 | p 32 07 | Bombchus (5) | child and Dodongo_Clear and Wallet | shop more
> Hyrule Field
> Temple of Time
> Hyrule Castle | child
> Outside Ganon's Castle | adult

@ Temple of Time
* Sheik in the Temple | x Sheik in the Temple | Prelude of Light | adult and Forest_Clear | song
* Zelda's Light Arrows | x Light Arrows | Light Arrows | adult and Shadow_Medallion and Spirit_Medallion
> Market
> Beyond the Door of Time | open_door or child and Ocarina(2) and Song_of_Time and stones

@ Beyond the Door of Time | +both
* Rauru's Gift | x Light Medallion | Light Medallion | | reward
> Temple of Time

@ Hyrule Castle
! Met Zelda | child
* Impa's Song | x Zelda's Lullaby | Zelda's Lullaby | child | song
* Hyrule Castle Great Fairy | x Hyrule Castle Great Fairy | Din's Fire | child and Bombs and lullaby
* Hyrule Castle Grotto Skulltula | s 0E 02 | Gold Skulltula Token | storms and hidden and boom and Bombs | skull outside
* Hyrule Castle Tree Skulltula | s 0E 04 | Gold Skulltula Token | child | skull outside
> Market

@ Outside Ganon's Castle
* Ganon's Castle Great Fairy | x Ganon's Castle Great Fairy | Double Defense | gold and lullaby
* Ganon's Castle Wall Skulltula | s 0E 01 | Gold Skulltula Token |  | skull outside
> Market
> Ganon's Castle | open_bridge or Shadow_Medallion and Spirit_Medallion and Light_Arrows

@ Lon Lon Ranch
* Talon's Cuccos | g 4C 14 | Bottle of Milk | child and Met_Zelda
* Lon Lon Ranch Tower | i 4C 01 | Piece of Heart | child
* Malon's Song | x Epona's Song | Epona's Song | child and Met_Zelda and Ocarina | song
* Lon Lon Ranch Stable Cow 1 | w 36 FF86 | Blue Rupee | epona | cow
* Lon Lon Ranch Stable Cow 2 | w 36 FFFD | Blue Rupee | epona | cow
* Lon Lon Ranch Tower Cow 1 | w 4C FF72 | Blue Rupee | epona | cow
* Lon Lon Ranch Tower Cow 2 | w 4C FF94 | Blue Rupee | epona | cow
! Malon's Race | adult and epona
* Lon Lon Ranch House Skulltula | s 0B 01 | Gold Skulltula Token | boom | skull outside
* Lon Lon Ranch Shed Skulltula | s 0B 02 | Gold Skulltula Token | child | skull outside
* Lon Lon Ranch Back Wall Skulltula | s 0B 04 | Gold Skulltula Token | boom | skull outside
* Lon Lon Ranch Tree Skulltula | s 0B 08 | Gold Skulltula Token | child | skull outside
* Lon Lon Ranch Grotto Scrub 1 | d 3E 118A FC | Deku Nuts (5) | child | scrub
* Lon Lon Ranch Grotto Scrub 2 | d 3E 12B1 FC | Arrows (30) | child | scrub
* Lon Lon Ranch Grotto Scrub 3 | d 3E 13EB FC | Bombs (5) | child | scrub
> Hyrule Field

@ Kakariko
* Anju's Cuccos | g 52 0F | Bottle | child
* Man on the Roof | g 52 3E | Piece of Heart | hook
* Impa's House Cage | i 37 01 | Piece of Heart | child
* Impa's House Cow | w 37 8C | Blue Rupee | epona | cow
* Windmill | i 48 01 | Piece of Heart | boom or adult and time
* Windmill Man's Song | x Song of Storms | Song of Storms | adult and Ocarina | song
* Kakariko Redead Grotto | c 3E 0A | Huge Rupee | blast and hidden
* Kakariko Open Grotto | c 3E 08 | Blue Rupee | child or hook
* Kakariko Shooting Gallery | g 42 30 | Bow | bow
* 10 Gold Skulltulas | g 50 45 | Wallet | Gold_Skulltula_Token(10) | prize
* 20 Gold Skulltulas | g 50 39 | Stone of Agony | Gold_Skulltula_Token(20) | prize
* 30 Gold Skulltulas | g 50 46 | Wallet | Gold_Skulltula_Token(30) | prize
* 40 Gold Skulltulas | g 50 03 | Bombchus | Gold_Skulltula_Token(40) | prize
* 50 Gold Skulltulas | g 50 3E | Piece of Heart | Gold_Skulltula_Token(50) | prize
* Sheik in Kakariko | x Sheik in Kakariko | Nocturne of Shadow | adult and Forest_Clear and Fire_Clear and Water_Clear | song
* Kakariko Gate Skulltula | s 10 02 | Gold Skulltula Token | child | skull outside
* Kakariko Watchtower Skulltula | s 10 04 | Gold Skulltula Token | sling | skull outside
* Kakariko Building Site Skulltula | s 10 08 | Gold Skulltula Token | child | skull outside
* Kakariko House Skulltula | s 10 10 | Gold Skulltula Token | child | skull outside
* Kakariko Tree Skulltula | s 10 20 | Gold Skulltula Token | child | skull outside
* Kakariko Roof Skulltula | s 10 40 | Gold Skulltula Token | hook | skull outside
* Kakariko Bazaar Shelf 1 | p 2C 08 | Blue Rupee | adult | shop
* Kakariko Bazaar Shelf 2 | p 2C 09 | Bombs (5) | adult | shop
* Kakariko Bazaar Shelf 3 | p 2C 0A | Deku Nuts (5) | adult | shop
* Kakariko Bazaar Shelf 4 | p 2C 0B | Recovery Heart | adult | shop
* Kakariko Bazaar Shelf 5 | p 2C 0C | Arrows (10) | adult | shop more
* Kakariko Bazaar Shelf 6 | p 2C 0D | Arrows (10) | adult | shop more
* Kakariko Bazaar Shelf 7 | p 2C 0E | Deku Stick | adult | shop more
* Kakariko Bazaar Shelf 8 | p 2C 0F | Arrows (30) | adult | shop more
* Kakariko Potion Shop Shelf 1 | p 30 00 | Blue Rupee | adult | shop
* Kakariko Potion Shop Shelf 2 | p 30 01 | Blue Rupee | adult and Wallet(2) | shop
* Kakariko Potion Shop Shelf 3 | p 30 02 | Blue Rupee | adult | shop
* Kakariko Potion Shop Shelf 4 | p 30 03 | Blue Rupee | adult | shop
* Kakariko Potion Shop Shelf 5 | p 30 04 | Deku Nuts (5) | adult | shop more
* Kakariko Potion Shop Shelf 6 | p 30 05 | Blue Rupee | adult | shop more
* Kakariko Potion Shop Shelf 7 | p 30 06 | Blue Rupee | adult | shop more
* Kakariko Potion Shop Shelf 8 | p 30 07 | Blue Rupee | adult and Wallet | shop more
> Hyrule Field
> Graveyard
> Bottom of the Well | child and storms
> Death Mountain Trail | adult or open_gate or Met_Zelda

@ Graveyard
* Graveyard Shield Grave | c 40 00 | Hylian Shield
* Graveyard Redead Grave | c 3F 00 | Piece of Heart | sun
* Royal Family's Tomb Chest | c 41 00 | Bombs (5) | lullaby and fire
* Royal Family's Tomb Song | x Sun's Song | Sun's Song | lullaby and (sword or sling or Bombs) | song
* Dampe's Digging Tour | i 53 08 | Piece of Heart | child
* Graveyard Crate | i 53 04 | Piece of Heart | long or adult and Beans
* Dampe's Race Chest | c 48 00 | Hookshot | adult
* Dampe's Race Second Prize | i 48 07 | Piece of Heart | adult
* Graveyard Soil Skulltula | s 10 01 | Gold Skulltula Token | child and bottle | skull outside
* Graveyard Wall Skulltula | s 10 80 | Gold Skulltula Token | boom | skull outside
> Kakariko

@ Graveyard Ledge
> Graveyard
> Shadow Temple | adult and din and lens

@ Death Mountain Trail
* Death Mountain Trail Chest | c 60 01 | Purple Rupee | blast
* Death Mountain Trail Alcove | i 60 1E | Piece of Heart | blast or hover
* Death Mountain Trail Storms Grotto | c 3E 17 | Blue Rupee | storms and hidden
* Death Mountain Trail Soil Skulltula | s 0F 02 | Gold Skulltula Token | child and bottle and (Bombs or Strength) | skull outside
* Death Mountain Trail Boulder Skulltula | s 0F 04 | Gold Skulltula Token | blast | skull outside
> Kakariko
> Goron City
> Dodongo's Cavern | blast or Strength
> Death Mountain Summit | blast

@ Death Mountain Summit
* Death Mountain Great Fairy | x Death Mountain Great Fairy | Magic | blast and lullaby
* Death Mountain Cow Grotto Cow | w 3E 98C | Blue Rupee | epona and blast | cow
* Biggoron | g 60 57 | Biggoron's Sword | adult | junk
* Death Mountain Trail Upper Skulltula | s 0F 08 | Gold Skulltula Token | hammer | skull outside
* Death Mountain Summit Skulltula | s 0F 10 | Gold Skulltula Token | hammer | skull outside
> Death Mountain Trail
> Crater Top

@ Goron City
* Darunia's Joy | g 62 54 | Strength | child and lullaby and saria
* Rolling Goron | g 62 34 | Bombs | child and Bombs
* Link the Goron | g 62 2C | Goron Tunic | stop
* Goron City Pot | i 62 1F | Piece of Heart | child and Bombs and (din or lullaby)
* Goron City Maze Left | c 62 00 | Huge Rupee | hammer or silver
* Goron City Maze Right | c 62 01 | Purple Rupee | hammer or silver
* Goron City Maze Middle | c 62 02 | Purple Rupee | hammer or silver
* Goron City Platform Skulltula | s 0F 20 | Gold Skulltula Token | hook | skull outside
* Goron City Maze Skulltula | s 0F 40 | Gold Skulltula Token | child and Bombs | skull outside
* Goron City Grotto Scrub 1 | d 3E 118A FB | Deku Nuts (5) | adult and time and Goron_Tunic | scrub
* Goron City Grotto Scrub 2 | d 3E 12B1 FB | Arrows (30) | adult and time and Goron_Tunic | scrub
* Goron City Grotto Scrub 3 | d 3E 13EB FB | Bombs (5) | adult and time and Goron_Tunic | scrub
* Goron Shop Shelf 1 | p 2E 00 | Bombs (5) | child and Bombs or stop | shop
* Goron Shop Shelf 2 | p 2E 01 | Bombs (10) | child and Bombs or stop | shop
* Goron Shop Shelf 3 | p 2E 02 | Bombs (20) | child and Bombs or stop | shop
* Goron Shop Shelf 4 | p 2E 03 | Bombs (20) | (child and Bombs or stop) and Wallet | shop
* Goron Shop Shelf 5 | p 2E 04 | Blue Rupee | (child and Bombs or stop) and Wallet | shop more
* Goron Shop Shelf 6 | p 2E 05 | Recovery Heart | child and Bombs or stop | shop more
* Goron Shop Shelf 7 | p 2E 06 | Blue Rupee | child and Bombs or stop | shop more
* Goron Shop Shelf 8 | p 2E 07 | Recovery Heart | child and Bombs or stop | shop more
> Death Mountain Trail
> Lost Woods | blast
> Crater Bottom | stop
= stop | adult and (Strength or Bombs or Bow)

@ Crater Top
* Crater Grotto | c 3E 1A | Blue Rupee | blast
* Crater Wall | i 61 02 | Piece of Heart
* Crater Crate Skulltula | s 0F 80 | Gold Skulltula Token | child | skull outside
* Crater Scrub | d 61 FCAB | Bombs (5) | child | scrub
> Death Mountain Summit

@ Crater Bottom
* Crater Great Fairy | x Crater Great Fairy | Magic | hammer and lullaby
* Crater Hammer Grotto Scrub 1 | d 3E 118A F9 | Deku Nuts (5) | hammer | scrub
* Crater Hammer Grotto Scrub 2 | d 3E 12B1 F9 | Arrows (30) | hammer | scrub
* Crater Hammer Grotto Scrub 3 | d 3E 13EB F9 | Bombs (5) | hammer | scrub
> Goron City
> Crater Center | hover or hook

@ Crater Center
* Volcano Top | i 61 08 | Piece of Heart | adult and Beans and bolero
* Sheik in the Crater | x Sheik in the Crater | Bolero of Fire | adult | song
* Crater Soil Skulltula | s 0F 01 | Gold Skulltula Token | child and bottle | skull outside
> Crater Bottom | hover or hook
> Fire Temple | adult and Goron_Tunic

@ Zora's River Front
* Zora's River Tree Skulltula | s 11 02 | Gold Skulltula Token | child | skull outside
> Hyrule Field
> Zora's River | adult or Bombs

@ Zora's River
! Beans | child
* Frogs in the Rain | g 54 3E | Piece of Heart | child and storms
* Frogs' Song Game | g 54 76 | Piece of Heart | child and storms and lullaby and epona and saria and sun and time
* Zora's River Open Grotto | c 3E 09 | Blue Rupee
* Zora's River Pillar | i 54 04 | Piece of Heart | child or hover
* Zora's River Ledge | i 54 0B | Piece of Heart | child or hover
* Zora's River Ladder Skulltula | s 11 01 | Gold Skulltula Token | child | skull outside
* Zora's River Grotto Skulltula | s 11 08 | Gold Skulltula Token | hook | skull outside
* Zora's River Bridge Skulltula | s 11 10 | Gold Skulltula Token | hook | skull outside
* Zora's River Storms Grotto Scrub 1 | d 3E 93A EB | Blue Rupee | storms and hidden | scrub
* Zora's River Storms Grotto Scrub 2 | d 3E 99F EB | Blue Rupee | storms and hidden | scrub
> Zora's River Front
> Lost Woods | Scale or iron
> Zora's Domain | lullaby

@ Zora's Domain
! Letter Delivered | child and Rutos_Letter
* Diving Game | g 58 37 | Scale | child
* King Zora's Gift | g 58 2D | Zora Tunic | adult and Blue_Fire
* Zora's Domain Torches | c 58 00 | Piece of Heart | child
* Zora's Domain Waterfall Skulltula | s 11 40 | Gold Skulltula Token | hook | skull outside
* Zora Shop Shelf 1 | p 2F 00 | Blue Rupee | (child or Blue_Fire) and Wallet(2) | shop
* Zora Shop Shelf 2 | p 2F 01 | Arrows (10) | child or Blue_Fire | shop
* Zora Shop Shelf 3 | p 2F 02 | Recovery Heart | child or Blue_Fire | shop
* Zora Shop Shelf 4 | p 2F 03 | Arrows (30) | child or Blue_Fire | shop
* Zora Shop Shelf 5 | p 2F 04 | Deku Nuts (5) | child or Blue_Fire | shop more
* Zora Shop Shelf 6 | p 2F 05 | Arrows (10) | child or Blue_Fire | shop more
* Zora Shop Shelf 7 | p 2F 06 | Blue Rupee | (child or Blue_Fire) and Wallet | shop more
* Zora Shop Shelf 8 | p 2F 07 | Blue Rupee | child or Blue_Fire | shop more
> Zora's River
> Lake Hylia | child and Scale
> Zora's Fountain | Letter_Delivered

@ Zora's Fountain
* Zora's Fountain Iceberg | i 59 01 | Piece of Heart | adult
* Zora's Fountain Bottom | i 59 14 | Piece of Heart | diver
* Zora's Fountain Great Fairy | x Zora's Fountain Great Fairy | Farore's Wind | Bombs and lullaby
* Zora's Fountain Log Skulltula | s 11 04 | Gold Skulltula Token | boom | skull outside
* Zora's Fountain Cave Skulltula | s 11 20 | Gold Skulltula Token | silver and blast and hook | skull outside
* Zora's Fountain Tree Skulltula | s 11 80 | Gold Skulltula Token | child | skull outside
> Zora's Domain
> Jabu-Jabu | child and bottle and (sling or boom or Bombs)
> Ice Cavern | adult

@ Lake Hylia
* Lake Hylia Bottle | g 57 15 | Ruto's Letter | child and Scale
* Fishing as a Child | g 49 3E | Piece of Heart | child
* Fishing Grown Up | g 49 38 | Scale | adult and (Beans or Water_Clear)
* Lakeside Lab Dive | g 38 3E | Piece of Heart | Scale(2)
* Lakeside Lab Roof | i 57 1E | Piece of Heart | adult and Beans
* Lake Hylia Sunrise | g 57 58 | Fire Arrows | bow and Water_Clear
* Lake Hylia Soil Skulltula | s 12 01 | Gold Skulltula Token | child and bottle | skull outside
* Lake Hylia Island Skulltula | s 12 02 | Gold Skulltula Token | child | skull outside
* Lake Hylia Lab Wall Skulltula | s 12 04 | Gold Skulltula Token | boom | skull outside
* Lake Hylia Lab Crate Skulltula | s 12 08 | Gold Skulltula Token | iron and hook | skull outside
* Lake Hylia Tree Skulltula | s 12 10 | Gold Skulltula Token | long | skull outside
* Lake Hylia Grotto Scrub 1 | d 3E 118A EF | Deku Nuts (5) |  | scrub
* Lake Hylia Grotto Scrub 2 | d 3E 12B1 EF | Arrows (30) |  | scrub
* Lake Hylia Grotto Scrub 3 | d 3E 13EB EF | Bombs (5) |  | scrub
> Hyrule Field
> Zora's Domain | child and Scale
> Water Temple | diver and hook

@ Gerudo Valley
* Gerudo Valley Crate | i 5A 02 | Piece of Heart | child or long
* Gerudo Valley Waterfall | i 5A 01 | Piece of Heart | child or long
* Gerudo Valley Cow | w 5A FE3F | Blue Rupee | child and epona | cow
* Gerudo Valley Soil Skulltula | s 13 01 | Gold Skulltula Token | child and bottle | skull outside
* Gerudo Valley Waterfall Skulltula | s 13 02 | Gold Skulltula Token | boom | skull outside
> Hyrule Field
> Lake Hylia
> Gerudo Valley Far Side | adult and epona or long or adult and Carpenters

@ Gerudo Valley Far Side
* Gerudo Valley Chest | c 5A 00 | Purple Rupee | hammer
* Gerudo Valley Tent Skulltula | s 13 04 | Gold Skulltula Token | hook | skull outside
* Gerudo Valley Pillar Skulltula | s 13 08 | Gold Skulltula Token | hook | skull outside
* Gerudo Valley Storms Grotto Scrub 1 | d 3E 93A F0 | Blue Rupee | adult and storms and hidden | scrub
* Gerudo Valley Storms Grotto Scrub 2 | d 3E 99F F0 | Blue Rupee | adult and storms and hidden | scrub
> Gerudo Valley
> Gerudo Fortress

@ Gerudo Fortress
! Carpenters | bow or hook
* Gerudo Fortress Roof | c 5D 00 | Piece of Heart | hover or long
* Horseback Archery 1000 | g 5D 3E | Piece of Heart | epona and bow and Gerudo_Card
* Horseback Archery 1500 | g 5D 30 | Bow | epona and bow and Gerudo_Card
* Carpenters' Rescue | g 0C 3A | Gerudo Card | bow or hook
* Gerudo Fortress Archery Skulltula | s 14 01 | Gold Skulltula Token | hook and Gerudo_Card | skull outside
* Gerudo Fortress Roof Skulltula | s 14 02 | Gold Skulltula Token | hook and Gerudo_Card | skull outside
> Gerudo Valley Far Side
> Gerudo Training | adult and Gerudo_Card
> Haunted Wasteland | Gerudo_Card and (hover or long)

@ Haunted Wasteland
* Haunted Wasteland Torches | c 5E 00 | Purple Rupee | fire
* Haunted Wasteland Skulltula | s 15 02 | Gold Skulltula Token | hook | skull outside
> Gerudo Fortress
> Desert Colossus | lens and (hover or long)

@ Desert Colossus
* Sheik at the Colossus | x Sheik at the Colossus | Requiem of Spirit | | song
* Desert Colossus Arch | i 5C 0D | Piece of Heart | adult and Beans and requiem
* Colossus Great Fairy | x Colossus Great Fairy | Nayru's Love | Bombs and lullaby
* Desert Colossus Soil Skulltula | s 15 01 | Gold Skulltula Token | child and bottle | skull outside
* Desert Colossus Hill Skulltula | s 15 04 | Gold Skulltula Token | hook | skull outside
* Desert Colossus Tree Skulltula | s 15 08 | Gold Skulltula Token | hook | skull outside
* Desert Colossus Grotto Scrub 1 | d 3E 93A FD | Blue Rupee | silver | scrub
* Desert Colossus Grotto Scrub 2 | d 3E 99F FD | Blue Rupee | silver | scrub
> Spirit Temple

@ Deku Tree | Deku Tree
* Deku Tree Map Chest | c 00 03 | Map
* Deku Tree Slingshot Chest | c 00 01 | Slingshot
* Deku Tree Slingshot Room Side Chest | c 00 05 | Recovery Heart
* Deku Tree Compass Chest | c 00 02 | Compass
* Deku Tree Compass Room Side Chest | c 00 06 | Recovery Heart
* Deku Tree Basement Chest | c 00 04 | Recovery Heart
* Gohma's Heart | g 11 4F | Heart Container | gohma
* Deku Tree Reward | x Kokiri's Emerald | Kokiri's Emerald | gohma | reward
! Deku Clear | gohma
* Deku Tree Compass Room Skulltula | s 00 08 | Gold Skulltula Token |  | skull
* Deku Tree Basement Gate Skulltula | s 00 02 | Gold Skulltula Token |  | skull
* Deku Tree Basement Vines Skulltula | s 00 04 | Gold Skulltula Token | sling or boom | skull
* Deku Tree Back Room Skulltula | s 00 01 | Gold Skulltula Token | sling and boom and Bombs | skull
= gohma | Slingshot and Kokiri_Sword

@ Dodongo's Cavern | Dodongo's Cavern
* Dodongo's Cavern Map Chest | c 01 08 | Map
* Dodongo's Cavern Compass Chest | c 01 05 | Compass | Bombs or Strength
* Dodongo's Cavern Platform Chest | c 01 06 | Red Rupee | Bombs or Strength
* Dodongo's Cavern Bomb Bag Chest | c 01 04 | Bombs | (Bombs or Strength) and (sling or bow)
* Dodongo's Cavern Bridge Chest | c 01 0A | Deku Shield | dodongo
* Dodongo's Cavern Boss Room Chest | c 12 00 | Bombs (5) | dodongo
* King Dodongo's Heart | g 12 4F | Heart Container | dodongo
* Dodongo's Cavern Reward | x Goron's Ruby | Goron's Ruby | dodongo | reward
* Dodongo's Cavern Stairs Skulltula | s 01 01 | Gold Skulltula Token | (Bombs or Strength) and (boom or hook) | skull
* Dodongo's Cavern Alcove Skulltula | s 01 04 | Gold Skulltula Token | (Bombs or Strength) and (boom or hook) | skull
* Dodongo's Cavern Side Room Skulltula | s 01 10 | Gold Skulltula Token | Bombs or Strength | skull
* Dodongo's Cavern Scarecrow Skulltula | s 01 02 | Gold Skulltula Token | (Bombs or Strength) and long | skull
* Dodongo's Cavern Back Room Skulltula | s 01 08 | Gold Skulltula Token | Bombs and (sling or bow) | skull
* Dodongo's Cavern Lobby Scrub | d 01 FC3A | Blue Rupee | | scrub
* Dodongo's Cavern Upper Scrub 1 | d 01 666 | Deku Nuts (5) | Bombs | scrub
* Dodongo's Cavern Upper Scrub 2 | d 01 7FD | Deku Seeds (30) | Bombs | scrub
* Dodongo's Cavern Side Room Scrub | d 01 981 | Deku Stick | Bombs or Strength | scrub
! Dodongo Clear | dodongo
= dodongo | Bombs and (sling or bow) and sword

@ Jabu-Jabu | Jabu-Jabu
* Jabu-Jabu Boomerang Chest | c 02 01 | Boomerang
* Jabu-Jabu Map Chest | c 02 02 | Map | boom
* Jabu-Jabu Compass Chest | c 02 04 | Compass | boom
* Barinade's Heart | g 13 4F | Heart Container | boom
* Jabu-Jabu Reward | x Zora's Sapphire | Zora's Sapphire | boom | reward
* Jabu-Jabu Basement Lower Skulltula | s 02 01 | Gold Skulltula Token | boom | skull
* Jabu-Jabu Basement Upper Skulltula | s 02 02 | Gold Skulltula Token | boom | skull
* Jabu-Jabu Water Room Skulltula | s 02 04 | Gold Skulltula Token | boom | skull
* Jabu-Jabu Near Boss Skulltula | s 02 08 | Gold Skulltula Token | boom | skull
* Jabu-Jabu Scrub | d 02 FD1F | Deku Nuts (5) | boom and Scale | scrub

@ Forest Temple | Forest Temple
* Forest Temple First Room Chest | c 03 03 | Small Key
* Forest Temple First Stalfos Chest | c 03 00 | Small Key
* Forest Temple Raised Island Chest | c 03 05 | Recovery Heart | time or bow
* Forest Temple Map Chest | c 03 01 | Map | time or bow and (long or iron)
* Forest Temple Well Chest | c 03 09 | Small Key | bow and (time or long or iron)
* Forest Temple Eye Switch Chest | c 03 04 | Arrows (30) | Key(1) and Strength and bow
* Forest Temple Boss Key Chest | c 03 0E | Boss Key | Key(5) and Strength and bow
* Forest Temple Floormaster Chest | c 03 02 | Small Key | Key(5) and Strength and bow
* Forest Temple Bow Chest | c 03 0C | Bow | Key(3) and Strength
* Forest Temple Red Poe Chest | c 03 0D | Small Key | Key(3) and Strength and bow
* Forest Temple Blue Poe Chest | c 03 0F | Compass | Key(3) and Strength and bow
* Forest Temple Falling Ceiling Chest | c 03 07 | Arrows (10) | Key(5) and Strength and bow
* Forest Temple Basement Chest | c 03 0B | Arrows (5) | Key(5) and Strength and bow
* Phantom Ganon's Heart | g 14 4F | Heart Container | phantom
* Forest Temple Reward | x Forest Medallion | Forest Medallion | phantom | reward
! Forest Clear | phantom
* Forest Temple First Room Skulltula | s 03 02 | Gold Skulltula Token |  | skull
* Forest Temple Lobby Skulltula | s 03 08 | Gold Skulltula Token |  | skull
* Forest Temple Raised Island Skulltula | s 03 01 | Gold Skulltula Token | time or bow | skull
* Forest Temple Well Courtyard Skulltula | s 03 04 | Gold Skulltula Token | long and (time or bow) | skull
* Forest Temple Basement Skulltula | s 03 10 | Gold Skulltula Token | Key(5) and Strength and bow | skull
= phantom | Key(5) and Strength and bow and Boss_Key

@ Fire Temple | Fire Temple
* Fire Temple Near Boss Chest | c 04 01 | Small Key
* Fire Temple Flare Dancer Chest | c 04 00 | Bombs (10) | hammer
* Fire Temple Boss Key Chest | c 04 0C | Boss Key | hammer
* Fire Temple Lava Room Open Door Chest | c 04 04 | Small Key | Key(1)
* Fire Temple Lava Room Blocked Door Chest | c 04 02 | Small Key | Key(1) and Bombs
* Fire Temple Maze Lower Chest | c 04 03 | Small Key | climb
* Fire Temple Maze Side Chest | c 04 08 | Small Key | climb
* Fire Temple Map Chest | c 04 0A | Map | climb and Key(5) and bow
* Fire Temple Maze Shortcut Chest | c 04 0B | Small Key | climb and Key(5) and Bombs
* Fire Temple Maze Upper Chest | c 04 06 | Small Key | climb and Key(5)
* Fire Temple Scarecrow Chest | c 04 0D | Huge Rupee | climb and Key(5) and long and Ocarina
* Fire Temple Compass Chest | c 04 07 | Compass | climb and Key(6)
* Fire Temple Hammer Chest | c 04 05 | Megaton Hammer | climb and Key(7) and Bombs
* Fire Temple Highest Goron Chest | c 04 09 | Small Key | climb and Key(7) and hammer and time
* Volvagia's Heart | g 15 4F | Heart Container | volvagia
* Fire Temple Reward | x Fire Medallion | Fire Medallion | volvagia | reward
! Fire Clear | volvagia
* Fire Temple Boss Key Loop Skulltula | s 04 02 | Gold Skulltula Token | hammer | skull
* Fire Temple Song of Time Skulltula | s 04 01 | Gold Skulltula Token | Key(1) and time | skull
* Fire Temple Maze Skulltula | s 04 04 | Gold Skulltula Token | climb and Bombs | skull
* Fire Temple Scarecrow Climb Skulltula | s 04 10 | Gold Skulltula Token | climb and Key(5) and long and Ocarina | skull
* Fire Temple Scarecrow Top Skulltula | s 04 08 | Gold Skulltula Token | climb and Key(5) and long and Ocarina | skull
= climb | Key(3) and Strength and (Bombs or bow or hook)
= volvagia | hammer and Boss_Key and (hover or climb and Key(7) and Bombs)

@ Water Temple | Water Temple
* Water Temple Map Chest | c 05 02 | Map
* Water Temple Compass Chest | c 05 09 | Compass
* Water Temple Torches Chest | c 05 01 | Small Key | lullaby and (bow or fire)
* Water Temple Cracked Wall Chest | c 05 00 | Small Key | lullaby and Bombs and (bow or fire)
* Water Temple Dragon Chest | c 05 0A | Small Key | lullaby and Strength
* Water Temple Bow Target Chest | c 05 08 | Small Key | lullaby and Strength and bow and (hover or long)
* Water Temple Central Pillar Chest | c 05 06 | Small Key | lullaby and Key(5) and fire
* Water Temple Longshot Chest | c 05 07 | Hookshot | lullaby and Key(5)
* Water Temple River Chest | c 05 03 | Small Key | lullaby and Key(5) and time and bow
* Water Temple Boss Key Chest | c 05 05 | Boss Key | lullaby and Key(5) and long and Bombs and Strength
* Morpha's Heart | g 16 4F | Heart Container | morpha
* Water Temple Reward | x Water Medallion | Water Medallion | morpha | reward
! Water Clear | morpha
* Water Temple Gate Skulltula | s 05 01 | Gold Skulltula Token | lullaby and Bombs and (bow or fire) | skull
* Water Temple Falling Platforms Skulltula | s 05 02 | Gold Skulltula Token | lullaby and Key(5) and long | skull
* Water Temple Central Pillar Skulltula | s 05 04 | Gold Skulltula Token | lullaby and Key(5) and long and fire | skull
* Water Temple Near Boss Key Skulltula | s 05 08 | Gold Skulltula Token | lullaby and Key(5) and long and Bombs and Strength | skull
* Water Temple River Skulltula | s 05 10 | Gold Skulltula Token | lullaby and Key(5) and time | skull
= morpha | long and Boss_Key

@ Spirit Temple | Spirit Temple
* Spirit Temple Child Bridge Chest | c 06 08 | Deku Shield | young
* Spirit Temple Child Early Torches Chest | c 06 00 | Small Key | young
* Spirit Temple Child Climb North Chest | c 06 06 | Bombchus | young and Key(5)
* Spirit Temple Child Climb East Chest | c 06 0C | Deku Shield | young and Key(5)
* Spirit Temple Compass Chest | c 06 04 | Compass | silver and hook and lullaby
* Spirit Temple Early Adult Right Chest | c 06 07 | Small Key | silver and (bow or hook)
* Spirit Temple First Mirror Left Chest | c 06 0D | Recovery Heart | silver and Key(3)
* Spirit Temple First Mirror Right Chest | c 06 0E | Blue Rupee | silver and Key(3)
* Spirit Temple Map Chest | c 06 03 | Map | statue and fire
* Spirit Temple Sun Block Chest | c 06 01 | Small Key | statue and fire
* Spirit Temple Statue Northeast Chest | c 06 0F | Blue Rupee | statue and lullaby and hover
* Spirit Temple Statue Hand Chest | c 06 02 | Small Key | statue and lullaby
* Silver Gauntlets Chest | c 5C 0B | Strength | silver and Key(5) and hook and Bombs
* Spirit Temple Four Armos Chest | c 06 05 | Small Key | upper
* Spirit Temple Hallway Right Chest | c 06 14 | Recovery Heart | upper and lens
* Spirit Temple Hallway Left Chest | c 06 15 | Recovery Heart | upper and lens
* Mirror Shield Chest | c 5C 09 | Mirror Shield | silver and Key(4) and Bombs
* Spirit Temple Boss Key Chest | c 06 0A | Boss Key | silver and Key(5) and lullaby and bow and hook
* Spirit Temple Topmost Chest | c 06 12 | Bombs (20) | silver and Key(5) and mirror and (bow or hook)
* Twinrova's Heart | g 17 4F | Heart Container | twinrova
* Spirit Temple Reward | x Spirit Medallion | Spirit Medallion | twinrova | reward
* Spirit Temple Fence Skulltula | s 06 10 | Gold Skulltula Token | young | skull
* Spirit Temple Child Climb Skulltula | s 06 08 | Gold Skulltula Token | young and Boomerang and Key(5) | skull
* Spirit Temple Boulder Room Skulltula | s 06 02 | Gold Skulltula Token | silver and time and (bow or hook) | skull
* Spirit Temple Statue Skulltula | s 06 04 | Gold Skulltula Token | statue and hook and hover | skull
* Spirit Temple Sun Hall Skulltula | s 06 01 | Gold Skulltula Token | silver and Key(5) and hook and Bombs | skull
= young | child and (Boomerang or Slingshot)
= statue | silver and Key(3)
= upper | silver and Key(4) and mirror and Bombs
= twinrova | silver and Key(5) and mirror and Bombs and hook and Boss_Key

@ Shadow Temple | Shadow Temple
* Shadow Temple Map Chest | c 07 01 | Map | hook or hover
* Shadow Temple Hover Boots Chest | c 07 07 | Hover Boots | hook or hover
* Shadow Temple Compass Chest | c 07 03 | Compass | hover
* Shadow Temple Silver Rupee Chest | c 07 02 | Small Key | hover
* Shadow Temple Blades Visible Chest | c 07 0C | Blue Rupee | deep
* Shadow Temple Blades Invisible Chest | c 07 16 | Arrows (30) | deep
* Shadow Temple Falling Spikes Lower Chest | c 07 05 | Arrows (10) | deep
* Shadow Temple Falling Spikes Upper Chest | c 07 06 | Blue Rupee | deep and Strength
* Shadow Temple Falling Spikes Switch Chest | c 07 04 | Small Key | deep and Strength
* Shadow Temple Invisible Spikes Chest | c 07 09 | Blue Rupee | deep and Key(2)
* Shadow Temple Skull Pot | i 07 01 | Small Key | deep and Key(2) and hook
* Shadow Temple Wind Hint Chest | c 07 15 | Arrows (10) | deep and Key(3) and hook
* Shadow Temple After Wind Chest | c 07 08 | Blue Rupee | deep and Key(3) and hook
* Shadow Temple After Wind Hidden Chest | c 07 14 | Small Key | deep and Key(3) and hook
* Shadow Temple Spike Walls Chest | c 07 0A | Blue Rupee | ship
* Shadow Temple Boss Key Chest | c 07 0B | Boss Key | ship
* Shadow Temple Floormaster Chest | c 07 0D | Small Key | ship
* Bongo Bongo's Heart | g 18 4F | Heart Container | bongo
* Shadow Temple Reward | x Shadow Medallion | Shadow Medallion | bongo | reward
* Shadow Temple Blades Skulltula | s 07 08 | Gold Skulltula Token | deep | skull
* Shadow Temple Falling Spikes Skulltula | s 07 02 | Gold Skulltula Token | deep and hook | skull
* Shadow Temple Giant Pot Skulltula | s 07 01 | Gold Skulltula Token | deep and Key(2) and hook | skull
* Shadow Temple Ship Skulltula | s 07 10 | Gold Skulltula Token | ship and long | skull
* Shadow Temple Three Pots Skulltula | s 07 04 | Gold Skulltula Token | ship | skull
= deep | hover and Key(1) and Bombs
= ship | deep and Key(4) and hook and Strength and lullaby
= bongo | ship and Key(5) and Boss_Key and bow

@ Bottom of the Well | Bottom of the Well
* Bottom of the Well Front Fake Wall Chest | c 08 08 | Small Key | lens
* Bottom of the Well Right Fake Wall Chest | c 08 05 | Small Key | lens
* Bottom of the Well Front Bombable Chest | c 08 02 | Bombchus | Bombs
* Bottom of the Well Back Bombable Chest | c 08 04 | Deku Nuts (10) | Bombs and lens
* Bottom of the Well Underwater Left Chest | c 08 09 | Recovery Heart | lullaby
* Bottom of the Well Underwater Front Chest | c 08 10 | Bombs (10) | lullaby
* Bottom of the Well Coffin | i 08 01 | Small Key | lens
* Bottom of the Well Compass Chest | c 08 01 | Compass | lens
* Bottom of the Well Center Skulltula Chest | c 08 0E | Deku Nuts (5) | lens
* Bottom of the Well Fire Keese Chest | c 08 0A | Deku Shield | lens and Key(3)
* Bottom of the Well Like Like Chest | c 08 0C | Hylian Shield | lens and Key(3)
* Bottom of the Well Map Chest | c 08 07 | Map | Bombs and lens
* Bottom of the Well Invisible Chest | c 08 14 | Huge Rupee | lullaby and lens
* Bottom of the Well Lens of Truth Chest | c 08 03 | Lens of Truth | lullaby and Kokiri_Sword
* Bottom of the Well East Room Skulltula | s 08 02 | Gold Skulltula Token | boom and lens and Key(3) | skull
* Bottom of the Well West Room Skulltula | s 08 04 | Gold Skulltula Token | boom and lens and Key(3) | skull
* Bottom of the Well Cage Skulltula | s 08 01 | Gold Skulltula Token | boom and lens and Key(3) | skull

@ Ice Cavern | Ice Cavern
! Blue Fire | bottle
* Ice Cavern Map Chest | c 09 00 | Map | bottle
* Ice Cavern Compass Chest | c 09 01 | Compass | bottle
* Ice Cavern Red Ice | i 09 01 | Piece of Heart | bottle
* Ice Cavern Iron Boots Chest | c 09 02 | Iron Boots | bottle
* Sheik in the Ice Cavern | x Sheik in the Ice Cavern | Serenade of Water | bottle | song
* Ice Cavern Block Room Skulltula | s 09 01 | Gold Skulltula Token | bottle and hook | skull
* Ice Cavern Scythe Room Skulltula | s 09 02 | Gold Skulltula Token | bottle and hook | skull
* Ice Cavern Heart Room Skulltula | s 09 04 | Gold Skulltula Token | bottle and hook | skull

@ Gerudo Training | Gerudo Training
* Gerudo Training Lobby Left Chest | c 0B 13 | Blue Rupee | bow
* Gerudo Training Lobby Right Chest | c 0B 07 | Arrows (10) | bow
* Gerudo Training Stalfos Chest | c 0B 00 | Small Key
* Gerudo Training Beamos Chest | c 0B 01 | Small Key | Bombs
* Gerudo Training Wolfos Chest | c 0B 11 | Arrows (30) | hook
* Gerudo Training Heavy Block Chest 1 | c 0B 0F | Huge Rupee | hook and silver and lens
* Gerudo Training Heavy Block Chest 2 | c 0B 0E | Blue Rupee | hook and silver and lens
* Gerudo Training Heavy Block Chest 3 | c 0B 14 | Small Key | hook and silver and lens
* Gerudo Training Heavy Block Chest 4 | c 0B 02 | Blue Rupee | hook and silver and lens
* Gerudo Training Eye Statue Chest | c 0B 03 | Small Key | hook and lens and bow
* Gerudo Training Scarecrow Chest | c 0B 04 | Small Key | hook and lens and bow
* Gerudo Training Hammer Room Clear Chest | c 0B 12 | Arrows (10) | hook and lens
* Gerudo Training Hammer Room Switch Chest | c 0B 10 | Small Key | hook and lens and hammer
* Gerudo Training Alcove | i 0B 01 | Small Key | hook and lens and time
* Gerudo Training Maze Right Middle Chest | c 0B 05 | Bombchus (5) | hook and lens and time
* Gerudo Training Maze Right Side Chest | c 0B 08 | Arrows (30) | hook and lens and time
* Gerudo Training Underwater Chest | c 0B 0D | Small Key | hook and lens and time and diver
* Gerudo Training Hidden Ceiling Chest | c 0B 0B | Small Key | Key(3) and lens
* Gerudo Training Maze Chest 1 | c 0B 06 | Purple Rupee | Key(4)
* Gerudo Training Maze Chest 2 | c 0B 0A | Red Rupee | Key(6)
* Gerudo Training Maze Chest 3 | c 0B 09 | Arrows (30) | Key(7)
* Gerudo Training Ice Arrows Chest | c 0B 0C | Ice Arrows | Key(9)

@ Ganon's Castle | Ganon's Castle
* Ganon's Castle Forest Trial Chest | c 0D 09 | Blue Rupee
* Ganon's Castle Water Trial Left Chest | c 0D 07 | Blue Rupee
* Ganon's Castle Water Trial Right Chest | c 0D 06 | Recovery Heart
* Ganon's Castle Shadow Trial Front Chest | c 0D 08 | Blue Rupee | burn or hook or hover or time
* Ganon's Castle Shadow Trial Back Chest | c 0D 05 | Strength | burn or long and (hover or din)
* Ganon's Castle Light Trial Left Chest 1 | c 0D 0C | Blue Rupee | gold
* Ganon's Castle Light Trial Left Chest 2 | c 0D 0B | Blue Rupee | gold
* Ganon's Castle Light Trial Left Chest 3 | c 0D 0D | Recovery Heart | gold
* Ganon's Castle Light Trial Right Chest 1 | c 0D 0E | Blue Rupee | gold
* Ganon's Castle Light Trial Right Chest 2 | c 0D 0A | Arrows (30) | gold
* Ganon's Castle Light Trial Right Chest 3 | c 0D 0F | Blue Rupee | gold
* Ganon's Castle Light Trial Hidden Enemies Chest | c 0D 10 | Small Key | gold and lens
* Ganon's Castle Light Trial Lullaby Chest | c 0D 11 | Small Key | gold and Key(1) and lullaby
* Ganon's Castle Spirit Trial Crystal Chest | c 0D 12 | Bombchus (20) | hook
* Ganon's Castle Spirit Trial Hidden Chest | c 0D 14 | Arrows (10) | hook and Bombchus and lens
* Ganon's Tower Boss Key Chest | c 0A 0B | Boss Key | trials
* Ganon's Castle Scrub 1 | d 0D FF43 | Blue Rupee | lens | scrub
* Ganon's Castle Scrub 2 | d 0D FFAC | Arrows (30) | lens | scrub
* Ganon's Castle Scrub 3 | d 0D 5C | Bombs (5) | lens | scrub
* Ganon's Castle Scrub 4 | d 0D D2 | Blue Rupee | lens | scrub
! Won | Boss_Key and light and trials
= light | bow and Light_Arrows and Magic
= trials | no_trials or light and forest_trial and fire_trial and water_trial and shadow_trial and spirit_trial and light_trial
= forest_trial | fire
= fire_trial | gold and Goron_Tunic and long
= water_trial | Blue_Fire and hammer
= shadow_trial | hammer and hover and lens and long
= spirit_trial | hook and Bombs and Bombchus and mirror
= light_trial | gold and hook and lullaby and lens and Key(2)
"""
