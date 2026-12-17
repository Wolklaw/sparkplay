"""Majora's Mask: everything there is to find, and what it takes to get to it. rules.py says how
it's written.

What the running game calls a place: "c", "i" and "g" as in Ocarina of Time (oot_logic.py), and "g"
with only a row where nothing else in the game gives that; "w" is something given by someone who
gets about, with who and the row; "m" is a cow, with the scene, and in a hole which;
"s" is a Gold Skulltula's token, with the scene and which; "f" is a stray fairy, with the scene, what the game
remembers it by (0 a switch, 1 a chest, 2 something lying about) and which of those; "x" is something we look out for ourselves (mm_run.py).

The three days can be started over as often as one likes, so whatever can be done on some day can
be done. Where it can be done several ways, what's asked for is what the game itself would have
you use. Title deeds and letters stay where they are."""

TEXT = """
= fire    | Bow and Fire_Arrows and Magic
= ice     | Bow and Ice_Arrows and Magic
= light   | Bow and Light_Arrows and Magic
= bubble  | Deku_Mask and Magic
= shoot   | Bow or bubble
= blast   | Bombs or Blast_Mask
= pound   | Bombs or Blast_Mask or Goron_Mask
= lens    | Lens_of_Truth and Magic
= bottle  | Bottle or Bottle_of_Red_Potion or Bottle_of_Milk or Bottle_of_Gold_Dust or Bottle_of_Chateau_Romani
= epona   | Eponas_Song
= beans   | Magic_Beans and bottle
= swamp_house   | Deku_Mask and beans and Sonata_of_Awakening and Hookshot and Zora_Mask and shoot
= ocean_house   | Hookshot and pound and Captains_Hat and fire and Goron_Mask
= swamp_spirits | Deku_Mask and Swamp_Skulltula_Token(30)
= ocean_spirits | Hookshot and pound and Ocean_Skulltula_Token(30)
= woodfall_all  | Sonata_of_Awakening and Woodfall_Door and Bow and Great_Fairys_Mask
= snowhead_all  | Snowhead_Door and fire and lens and blast and Great_Fairys_Mask
= bay_all       | Temple_Waters and ice and fire and Great_Fairys_Mask
= tower_all     | Tower_Keys and light and Mirror_Shield and fire and Deku_Mask and blast
= woodfall_fairies | Woodfall_Stray_Fairy(15)
= snowhead_fairies | Snowhead_Stray_Fairy(15)
= bay_fairies      | Great_Bay_Stray_Fairy(15)
= tower_fairies    | Stone_Tower_Stray_Fairy(15)

@ Start
* Mask Salesman's Mask       | x Salesman Mask | Deku Mask
* Mask Salesman's Song       | x Salesman Song | Song of Healing | | song
* Town Great Fairy           | x Fairy Town    | Magic
* Town Great Fairy's Mask    | x Fairy Mask    | Great Fairy's Mask
* Bombers' Notebook          | g 50            | Bombers' Notebook | shoot
* Bombers' Hideout Chest     | c 29 00         | Silver Rupee | shoot and blast
* South Clock Town Chest     | c 6F 00         | Red Rupee | Hookshot
* Festival Tower Chest       | c 6F 01         | Purple Rupee | Hookshot
* Clock Tower Heart Piece    | i 6F 0A         | Piece of Heart | Deku_Mask and Moons_Tear
* North Clock Town Tree      | i 6E 0A         | Piece of Heart
* East Clock Town Chest      | c 6C 0A         | Silver Rupee
* Inn Staff Room Chest       | c 61 00         | Silver Rupee
* Inn Guest Room Chest       | c 61 01         | Silver Rupee
* Anju's Grandmother 1       | w 27B 0C        | Piece of Heart | All_Night_Mask
* Anju's Grandmother 2       | w 27B 0C        | Piece of Heart | All_Night_Mask
* Hand in the Toilet         | g 61 0C         | Piece of Heart | Deku_Mask and Moons_Tear
* Swordsman's School         | g 54 0C         | Piece of Heart
* Treasure Chest Game        | g 17 0C         | Piece of Heart | Goron_Mask
* Town Archery 1             | g 20 23         | Bow | Bow
* Town Archery 2             | g 20 0C         | Piece of Heart | Bow
* Honey and Darling          | g 11 0C         | Piece of Heart | Bow and Bombs
* Deku Playground            | g 1E 0C         | Piece of Heart | Deku_Mask
* Post Office                | g 2E 0C         | Piece of Heart
* Postbox                    | w 1F2 0C        | Piece of Heart | Postmans_Hat
* Keaton's Quiz              | w 28C 0C        | Piece of Heart | Keaton_Mask
* Rosa Sisters               | g 6D 0C         | Piece of Heart | Kamaros_Mask
* Bank 1                     | g 6D 08         | Wallet
* Bank 2 | g 6D 177 0C | Piece of Heart | Wallet(2) | junk
* Bomb Shop                  | g 68 1B         | Bombs
* Bomb Shop's Big Bag        | g 68 1C         | Bombs
* Trading Post Fairy | g 34 02A 5E | Recovery Heart |  | shop
* Trading Post 50 Arrows | g 34 02A 20 | Arrows (30) |  | shop
* Trading Post Green Potion | g 34 02A 5C | Magic Jar |  | shop
* Trading Post Shield | g 34 02A 32 | Blue Rupee |  | shop
* Trading Post Deku Stick | g 34 02A 19 | Deku Stick |  | shop
* Trading Post 30 Arrows | g 34 02A 1F | Arrows (30) |  | shop
* Trading Post Deku Nuts | g 34 02A 2A | Deku Nuts (10) |  | shop
* Trading Post Red Potion | g 34 02A 5B | Recovery Heart |  | shop
* Bomb Shop Bombchus | g 68 02A 1A | Bombchus (10) |  | shop
* Bomb Shop Bombs | g 68 02A 16 | Bombs (10) |  | shop
* Curiosity Shop Mask        | g 7E            | All-Night Mask | Wallet(2)
* Bomb Lady's Mask           | g 8D            | Blast Mask
* Kafei's Keepsake           | g 80            | Keaton Mask | Kafeis_Mask
* Postman's Freedom          | g 84            | Postman's Hat | Kafeis_Mask
* Madame Aroma's Request     | g 8F            | Kafei's Mask
* Letter to Madame Aroma     | w 262 6F        | Bottle of Chateau Romani | Kafeis_Mask and Romanis_Mask
* Troupe Leader's Tears      | g 83            | Circus Leader's Mask | Deku_Mask and Goron_Mask and Zora_Mask and Romanis_Mask
* Mayor's Meeting            | g 12 0C         | Piece of Heart | Couples_Mask
* Guru-Guru's Mask           | g 8C            | Bremen Mask
* Giants' Song               | x Oath          | Oath to Order | Woodfall_Clear or Snowhead_Clear or Great_Bay_Clear or Stone_Tower_Clear | song
! Moons_Tear | shoot
! Won | Odolwas_Remains and Gohts_Remains and Gyorgs_Remains and Twinmolds_Remains and Oath_to_Order
> Termina Field

@ Termina Field
* Termina Underwater Chest   | c 2D 00 | Red Rupee | Zora_Mask
* Termina Grass Chest        | c 2D 01 | Red Rupee
* Termina Stump Chest        | c 2D 02 | Red Rupee | Hookshot
* Termina Grass Grotto       | c 07 1F | Bombchus (10)
* Termina Pillar Grotto      | c 07 1A | Red Rupee
* Peahat Grotto              | c 07 04 | Piece of Heart
* Dodongo Grotto             | c 07 00 | Piece of Heart | Bow or Goron_Mask
* Beehive Grotto             | i 07 02   | Piece of Heart | Zora_Mask and blast and (Bow or Hookshot)
* Gossip Stones              | w EF 0C | Piece of Heart | blast and ((Deku_Mask and Sonata_of_Awakening) or (Goron_Mask and Goron_Lullaby) or (Zora_Mask and New_Wave_Bossa_Nova))
* Termina Cow Grotto Cow 1 | m 07 1F | Blue Rupee | epona and blast | cow
* Termina Cow Grotto Cow 2 | m 07 1F | Blue Rupee | epona and blast | cow
* Termina Scrub | w 24C 0C | Piece of Heart | Wallet and shoot
* Kamaro's Mask              | g 89 | Kamaro's Mask | Song_of_Healing
> Southern Swamp
> Mountain Village | Bow and (pound or fire)
> Milk Road
> Great Bay | epona
> Road to Ikana

@ Southern Swamp
* Southern Swamp Scrub       | g 45 274 35 | Blue Rupee | Deku_Mask | scrub
* Road to Swamp Tree         | i 40 01 | Piece of Heart | shoot or Hookshot or Zora_Mask
* Road to Swamp Grotto       | c 07 1E | Red Rupee
* Swamp Archery 1            | g 24 23 | Bow | Bow
* Swamp Archery 2            | g 24 0C | Piece of Heart | Bow
* Southern Swamp Grotto      | c 07 1D | Red Rupee | Deku_Mask
* Woods of Mystery Grotto    | c 07 1C | Red Rupee
* Kotake's Bottle            | g 59 | Bottle of Red Potion
* Potion Shop Red Potion | g 0A 188 5B | Recovery Heart |  | shop
* Potion Shop Green Potion | g 0A 188 5C | Magic Jar |  | shop
* Potion Shop Blue Potion | g 0A 188 5D | Large Magic Jar |  | shop
* Saving Koume               | g 43 | Pictograph Box | bottle
* Pictograph Contest         | g 57 1C5 0C | Piece of Heart | Pictograph_Box and Deku_Mask
* Koume's Target Shooting    | g 57 168 0C | Piece of Heart | Bow and bottle and Woodfall_Clear
* Tourist Center Roof        | i 45 1E | Piece of Heart | Deku_Mask and Moons_Tear
* Song on the Stone          | x Soaring | Song of Soaring | Deku_Mask | song
* Spider House Mask          | g 8A | Mask of Truth | swamp_spirits
* Swamp Spider House Pot | s 27 1E | Swamp Skulltula Token | Deku_Mask and Hookshot and shoot | skull
* Swamp Spider House Water | s 27 08 | Swamp Skulltula Token | Deku_Mask and Hookshot and shoot | skull
* Swamp Spider House Main Room 1 | s 27 00 | Swamp Skulltula Token | Deku_Mask and Hookshot and shoot | skull
* Swamp Spider House Main Room 2 | s 27 0F | Swamp Skulltula Token | Deku_Mask and Hookshot and shoot | skull
* Swamp Spider House Main Room 3 | s 27 13 | Swamp Skulltula Token | Deku_Mask and Hookshot and shoot | skull
* Swamp Spider House Soil 1 | s 27 09 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Soil 2 | s 27 0B | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Soil 3 | s 27 0C | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Gold Room 1 | s 27 01 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Gold Room 2 | s 27 04 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Gold Room 3 | s 27 19 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Gold Room Hive | s 27 12 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Monument Room 1 | s 27 02 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Monument Room 2 | s 27 0D | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Monument Room 3 | s 27 0E | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Monument Room Crate 1 | s 27 0A | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Monument Room Crate 2 | s 27 1B | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Pot Room 1 | s 27 10 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Pot Room 2 | s 27 11 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Pot Room 3 | s 27 14 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Pot Room 4 | s 27 16 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Pot Room Hive 1 | s 27 17 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Pot Room Hive 2 | s 27 1C | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Pot Room Pot | s 27 05 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Tree Room 1 | s 27 06 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Tree Room 2 | s 27 07 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Tree Room Tree 1 | s 27 15 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Tree Room Tree 2 | s 27 18 | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Tree Room Tree 3 | s 27 1D | Swamp Skulltula Token | swamp_house | skull
* Swamp Spider House Tree Room Hive | s 27 1A | Swamp Skulltula Token | swamp_house | skull
> Deku Palace | Deku_Mask
> Woodfall | Deku_Mask
! Swamp_Deed | Deku_Mask and Moons_Tear

@ Deku Palace
* Deku Palace Garden         | i 2B 1E | Piece of Heart
* Bean Seller                | g 07 35 | Magic Beans
* Bean Grotto Chest          | c 07 05 | Red Rupee | Hookshot or beans
* Imprisoned Monkey          | x Sonata | Sonata of Awakening | beans | song
* Butler's Race              | g 8E | Mask of Scents | Woodfall_Clear and bottle

@ Woodfall
* Woodfall Chest 1           | c 46 00 | Red Rupee
* Woodfall Chest 2           | c 46 01 | Piece of Heart
* Woodfall Chest 3           | c 46 02 | Blue Rupee
* Woodfall Great Fairy       | x Fairy Woodfall | Great Spin Attack | woodfall_fairies
> Woodfall Temple | Sonata_of_Awakening

@ Woodfall Temple | Woodfall Temple
* Woodfall Temple Elevator Chest | c 1B 01 | Small Key
* Woodfall Temple Map Chest  | c 1B 1D | Map | Key(1)
* Woodfall Temple Compass Chest | c 1B 1C | Compass | Key(1)
* Woodfall Temple Bow Chest  | c 1B 1B | Bow | Key(1)
* Woodfall Temple Boss Key Chest | c 1B 1E | Boss Key | Key(1) and Bow
* Odolwa's Heart             | g 1F 0D | Heart Container | Key(1) and Bow and Boss_Key
* Odolwa                     | g 55 | Odolwa's Remains | Key(1) and Bow and Boss_Key | reward
* Woodfall Temple Entrance Fairy 1 | f 1B 0 2A | Woodfall Stray Fairy | shoot | stray
* Woodfall Temple Entrance Fairy 2 | f 1B 0 2C | Woodfall Stray Fairy | shoot | stray
* Woodfall Temple Entrance Fairy 3 | f 1B 0 2D | Woodfall Stray Fairy | shoot | stray
* Woodfall Temple Entrance Fairy 4 | f 1B 0 32 | Woodfall Stray Fairy | shoot | stray
* Woodfall Temple Main Room Baba Fairy | f 1B 0 2E | Woodfall Stray Fairy | | stray
* Woodfall Temple Main Room Pot Fairy | f 1B 2 1C | Woodfall Stray Fairy | | stray
* Woodfall Temple Main Room Bubble Fairy | f 1B 0 30 | Woodfall Stray Fairy | Key(1) and Bow and Great_Fairys_Mask | stray
* Woodfall Temple Main Room Switch Fairy | f 1B 1 17 | Woodfall Stray Fairy | Key(1) and Bow | stray
* Woodfall Temple Elevator Room Hive Fairy | f 1B 2 1E | Woodfall Stray Fairy | shoot | stray
* Woodfall Temple Bridge Room Skulltula Fairy | f 1B 0 31 | Woodfall Stray Fairy | Key(1) and Bow | stray
* Woodfall Temple Bridge Room Bubble Fairy | f 1B 0 2F | Woodfall Stray Fairy | Key(1) and Bow and Great_Fairys_Mask | stray
* Woodfall Temple Bridge Room Hive Fairy | f 1B 2 1D | Woodfall Stray Fairy | Key(1) and Bow | stray
* Woodfall Temple Dark Room Fairy | f 1B 1 19 | Woodfall Stray Fairy | Key(1) and Bow | stray
* Woodfall Temple Last Room Fairy | f 1B 0 2B | Woodfall Stray Fairy | Key(1) and Bow and Great_Fairys_Mask | stray
* Woodfall Temple Last Room Chest Fairy | f 1B 1 18 | Woodfall Stray Fairy | Key(1) and Bow | stray
! Woodfall_Door | Key(1)
! Woodfall_Clear | Key(1) and Bow and Boss_Key

@ Mountain Village
* Darmani's Mask             | g 79 | Goron Mask | lens and Song_of_Healing
* Frog Choir                 | w 022 0C | Piece of Heart | Don_Geros_Mask and Snowhead_Clear and Deku_Mask and Sonata_of_Awakening and Frogs_of_Great_Bay and Woodfall_Frog
* Mountain Village Spring Chest | c 5A 00 | Red Rupee | Snowhead_Clear and lens
* Mountain Village Spring Grotto | c 07 1B | Red Rupee | Snowhead_Clear and pound
* Smithy 1 | g 38 | Razor Sword | Wallet and (fire or (Goron_Mask and Hot_Water) or Snowhead_Clear)
* Smithy 2 | g 39 | Gilded Sword | Wallet and Gold_Dust and Razor_Sword
* Hungry Goron | g 88 | Don Gero's Mask | Goron_Mask and Magic and (fire or Goron_Lullaby)
> Goron Village
> Snowhead

@ Goron Village
* Hot Spring Grotto | c 07 02 | Red Rupee | blast and (fire or Snowhead_Clear or Hot_Water)
* Goron Village Path Grotto | c 07 19 | Bombchus (10) | Snowhead_Clear and blast
* Twin Islands Underwater Chest | c 5D 06 | Piece of Heart | Snowhead_Clear and Zora_Mask
* Twin Islands Second Chest  | c 5D 00 | Red Rupee | Snowhead_Clear and Zora_Mask
* Lens Cave 1                | c 07 01 | Lens of Truth
* Lens Cave 2 | c 07 03 | Red Rupee | lens and blast
* Lens Cave 3 | c 07 06 | Purple Rupee | lens and blast
* Baby Goron                 | x Lullaby | Goron Lullaby | Goron_Mask and Magic and (fire or Hot_Water) | song
* Powder Keg Trial | g 34 | Powder Keg | Goron_Mask and (fire or Snowhead_Clear)
* Goron Village Scrub        | g 4D 274 1D   | Bombs | Goron_Mask and Wallet
* Goron Shop Bombs | g 3D 02A 16 | Bombs (10) | Goron_Mask | shop
* Goron Shop Arrows | g 3D 02A 1E | Arrows (10) | Goron_Mask | shop
* Goron Shop Red Potion | g 3D 02A 5B | Recovery Heart | Goron_Mask | shop
* Goron Village Ledge        | i 4D 1E | Piece of Heart | Deku_Mask and Goron_Mask and Swamp_Deed
* Goron Race                 | g 6B 6A | Bottle of Gold Dust | Goron_Mask and Magic and Powder_Keg and Snowhead_Clear
! Mountain_Deed | Deku_Mask and Goron_Mask and Swamp_Deed
! Hot_Water | Goron_Mask and bottle and lens
! Gold_Dust | Goron_Mask and Magic and Powder_Keg and Snowhead_Clear and bottle

@ Snowhead
* Path to Snowhead Heart Piece | i 5B 08 | Piece of Heart | lens and Hookshot and Goron_Mask and Magic
* Path to Snowhead Grotto | c 07 13 | Red Rupee | Goron_Mask and Magic and blast
* Snowhead Great Fairy       | x Fairy Snowhead | Magic | Goron_Mask and Goron_Lullaby and Magic and snowhead_fairies
> Snowhead Temple | Goron_Mask and Goron_Lullaby and Magic

@ Snowhead Temple | Snowhead Temple
* Snowhead Temple Map Chest  | c 21 1D | Map | Key(1)
* Snowhead Temple Compass Chest | c 21 1C | Compass
* Snowhead Temple Block Room Chest | c 21 01 | Small Key | blast
* Snowhead Temple Icicle Room Chest | c 21 03 | Small Key | blast and Key(1) and Bow
* Snowhead Temple Bridge Room Chest | c 21 04 | Small Key | Key(1) and (fire or Hookshot)
* Snowhead Temple Fire Arrow Chest | c 21 1B | Fire Arrows | Key(2)
* Snowhead Temple Boss Key Chest | c 21 1E | Boss Key | Key(3) and fire
* Goht's Heart               | g 44 0D | Heart Container | fire and Key(3) and Boss_Key
* Goht                       | g 56 | Goht's Remains | fire and Key(3) and Boss_Key | reward
* Snowhead Temple Compass Room Snowball Fairy | f 21 2 1E | Snowhead Stray Fairy | blast | stray
* Snowhead Temple Compass Room Chest Fairy | f 21 1 19 | Snowhead Stray Fairy | Key(3) and fire and lens and blast | stray
* Snowhead Temple Block Room Fairy 1 | f 21 0 2F | Snowhead Stray Fairy | Key(3) and fire and lens and blast and Great_Fairys_Mask | stray
* Snowhead Temple Block Room Fairy 2 | f 21 0 30 | Snowhead Stray Fairy | Key(3) and fire and lens and blast and Great_Fairys_Mask | stray
* Snowhead Temple Icicle Room Fairy | f 21 1 15 | Snowhead Stray Fairy | Key(3) and fire and lens and blast | stray
* Snowhead Temple Tower Bottom Fairy | f 21 1 14 | Snowhead Stray Fairy | Key(3) and fire and lens and blast | stray
* Snowhead Temple Tower Ledge Fairy | f 21 1 17 | Snowhead Stray Fairy | Key(3) and fire and lens and blast | stray
* Snowhead Temple Torch Room Fairy | f 21 1 18 | Snowhead Stray Fairy | Key(3) and fire and lens and blast | stray
* Snowhead Temple Bridge Room Fairy | f 21 1 16 | Snowhead Stray Fairy | Key(3) and fire and lens and blast | stray
* Snowhead Temple Dark Room Fairy | f 21 0 2C | Snowhead Stray Fairy | Key(3) and fire and lens and blast and Great_Fairys_Mask | stray
* Snowhead Temple Map Room Fairy | f 21 0 32 | Snowhead Stray Fairy | Key(3) and fire and lens and blast and Great_Fairys_Mask | stray
* Snowhead Temple Map Room Chest Fairy | f 21 1 13 | Snowhead Stray Fairy | Key(3) and fire and lens and blast | stray
* Snowhead Temple Snow Room Fairy | f 21 0 2B | Snowhead Stray Fairy | Key(3) and fire and lens and blast and Great_Fairys_Mask | stray
* Snowhead Temple Dinolfos Fairy 1 | f 21 0 2D | Snowhead Stray Fairy | Key(3) and fire and lens and blast | stray
* Snowhead Temple Dinolfos Fairy 2 | f 21 0 31 | Snowhead Stray Fairy | Key(3) and fire and lens and blast | stray
! Snowhead_Door | Key(3)
! Snowhead_Clear | fire and Key(3) and Boss_Key

@ Milk Road
* Doggy Racetrack Chest      | c 41 00 | Purple Rupee | Hookshot or beans
* Doggy Race                 | g 41 0C | Piece of Heart | Mask_of_Truth
* Grog's Mask                | g 7F | Bunny Hood | Bremen_Mask
* Epona                      | x Epona | Epona's Song | Goron_Mask and Powder_Keg | song
* Protecting the Cows        | g 60 | Bottle of Milk | epona and Bow and Goron_Mask and Powder_Keg
* Cremia's Cart              | g 82 | Romani's Mask | Bow and epona and Goron_Mask and Powder_Keg
* Romani Ranch Cow 1 | m 10 | Blue Rupee | epona and Bow and Goron_Mask and Powder_Keg | cow
* Romani Ranch Cow 2 | m 10 | Blue Rupee | epona and Bow and Goron_Mask and Powder_Keg | cow
* Romani Ranch Cow 3 | m 10 | Blue Rupee | epona and Bow and Goron_Mask and Powder_Keg | cow
* Gorman Brothers' Race      | g 81 | Garo's Mask | epona

@ Great Bay
* Mikau                      | g 7A | Zora Mask | Song_of_Healing
* Great Bay Coast Grotto     | c 07 17 | Red Rupee
* Great Bay Cow Grotto Cow 1 | m 07 FF | Blue Rupee | epona and Hookshot | cow
* Great Bay Cow Grotto Cow 2 | m 07 FF | Blue Rupee | epona and Hookshot | cow
* Great Bay Coast Ledge      | i 37 05 | Piece of Heart | Magic_Beans and Hookshot and bottle
* Fisherman's Game           | g 37 0C | Piece of Heart | Great_Bay_Clear and Hookshot
* Feeding the Fish           | w 1D9 0C   | Piece of Heart | Zora_Mask and bottle
* Baby Zoras                 | x New Wave | New Wave Bossa Nova | Zora_Mask and Hookshot and bottle and Eggs | song
* Ocean Spider House Chest   | c 28 00 | Piece of Heart | Hookshot and pound and Captains_Hat and Bow and Goron_Mask
* Ocean Spider House Wallet  | w 20B 09 | Wallet | ocean_spirits
* Ocean Spider House Entrance 1 | s 28 0C | Ocean Skulltula Token | Hookshot and pound and shoot | skull
* Ocean Spider House Entrance 2 | s 28 0D | Ocean Skulltula Token | Hookshot and pound and shoot | skull
* Ocean Spider House Entrance 3 | s 28 0F | Ocean Skulltula Token | Hookshot and pound and shoot | skull
* Ocean Spider House Second Room 1 | s 28 05 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Second Room 2 | s 28 06 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Second Room 3 | s 28 0E | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Second Room 4 | s 28 1D | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Second Room 5 | s 28 1E | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Second Room 6 | s 28 17 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Second Room 7 | s 28 18 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Second Room 8 | s 28 1B | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Second Room Pot | s 28 0B | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Library 1 | s 28 02 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Library 2 | s 28 03 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Library 3 | s 28 04 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Library 4 | s 28 08 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Library 5 | s 28 15 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Library 6 | s 28 1C | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Library Painting | s 28 14 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Painting Room 1 | s 28 07 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Painting Room 2 | s 28 10 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Painting Room 3 | s 28 11 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Painting Room 4 | s 28 12 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Painting Room 5 | s 28 19 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Painting Room Painting | s 28 13 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Storeroom 1 | s 28 01 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Storeroom 2 | s 28 09 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Storeroom 3 | s 28 0A | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Storeroom Crate | s 28 16 | Ocean Skulltula Token | ocean_house | skull
* Ocean Spider House Storeroom Pot | s 28 1A | Ocean Skulltula Token | ocean_house | skull
* Pinnacle Rock Chest 1      | c 25 01 | Red Rupee | Seahorse
* Pinnacle Rock Chest 2      | c 25 02 | Red Rupee | Seahorse
* Seahorses                  | g 25 205 0C | Piece of Heart | Seahorse
! Seahorse | Zora_Mask and Pictograph_Box and bottle and Magic
! Eggs | Seahorse and Fortress
> Zora Cape
> Pirates' Fortress | Zora_Mask

@ Zora Cape
* Zora Cape Ledge Chest 1    | c 38 01 | Red Rupee | Hookshot
* Zora Cape Ledge Chest 2    | c 38 02 | Red Rupee | Hookshot
* Zora Cape Underwater Chest | c 38 00 | Purple Rupee | Zora_Mask
* Zora Cape Grotto           | c 07 15 | Red Rupee | pound
* Zora Cape Like Like        | i 38 07 | Piece of Heart | Zora_Mask
* Beaver Brothers 1          | g 4A 5A | Bottle | Zora_Mask and Hookshot
* Beaver Brothers 2          | g 4A 0C | Piece of Heart | Zora_Mask and Hookshot
* Evan's Jam                 | w 228 0C | Piece of Heart | Zora_Mask
* Zora Hall Scrub            | g 4C 274 5C | Blue Rupee | Zora_Mask | scrub
* Zora Shop Shield | g 4C 02A 32 | Blue Rupee | Zora_Mask | shop
* Zora Shop Arrows | g 4C 02A 1E | Arrows (10) | Zora_Mask | shop
* Zora Shop Red Potion | g 4C 02A 5B | Recovery Heart | Zora_Mask | shop
* Zora Hall Ledge            | i 4C 1E | Piece of Heart | Deku_Mask and Goron_Mask and Zora_Mask and Mountain_Deed
* Zora Cape Great Fairy      | x Fairy Great Bay | Double Defense | pound and Hookshot and bay_fairies
! Ocean_Deed | Deku_Mask and Goron_Mask and Zora_Mask and Mountain_Deed
> Great Bay Temple | Zora_Mask and New_Wave_Bossa_Nova and Hookshot and Magic

@ Pirates' Fortress
* Pirates' Fortress Moat 1   | c 3B 00 | Red Rupee
* Pirates' Fortress Moat 2   | c 3B 01 | Red Rupee
* Pirates' Fortress Moat 3   | c 3B 02 | Red Rupee
* Pirates' Fortress Sewer    | i 23 0C | Piece of Heart | Goron_Mask
* Pirates' Fortress Sewer Chest 1 | c 23 04 | Red Rupee | Goron_Mask
* Pirates' Fortress Sewer Chest 2 | c 23 06 | Blue Rupee | Goron_Mask
* Pirates' Fortress Maze Chest | c 23 01 | Red Rupee | Goron_Mask
* Pirates' Fortress Courtyard 1 | c 14 00 | Red Rupee | Goron_Mask
* Pirates' Fortress Courtyard 2 | c 14 01 | Red Rupee | Goron_Mask and Hookshot
* Pirates' Fortress Hookshot Chest | c 23 02 | Hookshot | Goron_Mask and shoot
* Pirates' Fortress Tank Chest | c 23 00 | Red Rupee | Goron_Mask and Hookshot
* Pirates' Fortress Guard Chest | c 23 03 | Silver Rupee | Goron_Mask and Hookshot
! Fortress | Goron_Mask and Hookshot and shoot

@ Great Bay Temple | Great Bay Temple
* Great Bay Temple Map Chest | c 49 1D | Map
* Great Bay Temple Compass Chest | c 49 1C | Compass
* Great Bay Temple Small Key Chest | c 49 01 | Small Key
* Great Bay Temple Ice Arrow Chest | c 49 1B | Ice Arrows | Key(1) and Bow
* Great Bay Temple Boss Key Chest | c 49 1E | Boss Key | ice and fire
* Gyorg's Heart              | g 5F 0D | Heart Container | ice and fire and Boss_Key
* Gyorg                      | g 57 | Gyorg's Remains | ice and fire and Boss_Key | reward
* Great Bay Temple Entrance Barrel Fairy | f 49 2 1C | Great Bay Stray Fairy | | stray
* Great Bay Temple Entrance Pot Fairy | f 49 2 1B | Great Bay Stray Fairy | | stray
* Great Bay Temple Map Room Pot Fairy | f 49 2 1E | Great Bay Stray Fairy | | stray
* Great Bay Temple Key Room Pot Fairy | f 49 2 1D | Great Bay Stray Fairy | | stray
* Great Bay Temple Like Like Fairy | f 49 1 19 | Great Bay Stray Fairy | Key(1) and ice and fire and pound | stray
* Great Bay Temple Wheel Room Fairy | f 49 0 32 | Great Bay Stray Fairy | Key(1) and ice and fire and pound and Great_Fairys_Mask | stray
* Great Bay Temple Wheel Room Bubble Fairy | f 49 0 30 | Great Bay Stray Fairy | Key(1) and ice and fire and pound and Great_Fairys_Mask | stray
* Great Bay Temple Pipe Room Fairy 1 | f 49 1 14 | Great Bay Stray Fairy | Key(1) and ice and fire and pound | stray
* Great Bay Temple Pipe Room Fairy 2 | f 49 1 17 | Great Bay Stray Fairy | Key(1) and ice and fire and pound | stray
* Great Bay Temple Frozen Room Barrel Fairy | f 49 2 1A | Great Bay Stray Fairy | Key(1) and ice and fire and pound | stray
* Great Bay Temple Frozen Room Chest Fairy | f 49 1 16 | Great Bay Stray Fairy | Key(1) and ice and fire and pound | stray
* Great Bay Temple Underwater Fairy 1 | f 49 0 2F | Great Bay Stray Fairy | Key(1) and ice and fire and pound and Great_Fairys_Mask | stray
* Great Bay Temple Underwater Fairy 2 | f 49 0 31 | Great Bay Stray Fairy | Key(1) and ice and fire and pound and Great_Fairys_Mask | stray
* Great Bay Temple Seesaw Room Fairy | f 49 1 15 | Great Bay Stray Fairy | Key(1) and ice and fire and pound | stray
* Great Bay Temple Last Room Fairy | f 49 1 18 | Great Bay Stray Fairy | Key(1) and ice and fire and pound | stray
! Temple_Waters | Key(1)
! Frogs_of_Great_Bay | ice and fire and Don_Geros_Mask
! Woodfall_Frog | Don_Geros_Mask
! Great_Bay_Clear | ice and fire and Boss_Key

@ Road to Ikana
* Road to Ikana Chest        | c 53 00 | Red Rupee | Hookshot
* Road to Ikana Grotto       | c 07 16 | Silver Rupee | Goron_Mask
* Invisible Soldier          | g 8B | Stone Mask | epona and lens and bottle
> Ikana Graveyard | epona

@ Ikana Graveyard
* Graveyard Grotto | c 07 18 | Purple Rupee | blast
* Captain Keeta              | c 43 00 | Captain's Hat | Sonata_of_Awakening and Bow and (Deku_Mask or Goron_Mask or Zora_Mask)
* Flat's Song                | x Storms | Song of Storms | Captains_Hat | song
* Beneath the Graveyard Chest | c 0C 03 | Purple Rupee | Captains_Hat and fire
* Iron Knuckle               | c 0C 00 | Piece of Heart | Captains_Hat and blast and lens
* Dampe's Treasure           | c 30 00 | Bottle | Captains_Hat and Bow
> Ikana Canyon | Hookshot and (Garos_Mask or Gibdo_Mask)

@ Ikana Canyon
* Ikana Canyon Ledge         | i 13 1E | Piece of Heart | Deku_Mask and Ocean_Deed
* Ikana Canyon Grotto        | c 07 14 | Blue Rupee
* Secret Shrine Chest 1      | c 60 00 | Silver Rupee | Shrine
* Secret Shrine Chest 2      | c 60 01 | Silver Rupee | Shrine
* Secret Shrine Chest 3      | c 60 02 | Silver Rupee | Shrine
* Secret Shrine Chest 4      | c 60 03 | Silver Rupee | Shrine
* Secret Shrine Heart Piece  | c 60 0A | Piece of Heart | Shrine and Hookshot
* Ikana Canyon Scrub         | g 13 274 5D | Blue Rupee | Wallet | scrub
* Couple's Reunion           | g 85 | Couple's Mask | Kafeis_Mask and epona
! Shrine | light
> Upper Canyon | ice

@ Upper Canyon
* Pamela's Father            | g 87 | Gibdo Mask | Song_of_Storms and Song_of_Healing and blast
* Spirit House               | w 1DE 0C | Piece of Heart | Bow and Hookshot
* Well Chest 1               | c 4B 01 | Purple Rupee | Well
* Well Chest 2               | c 4B 02 | Purple Rupee | Well
* Well Mirror Shield Chest   | c 4B 1B | Mirror Shield | Well and fire
* Ikana Castle Pillar | i 1D 0A | Piece of Heart | Castle and Deku_Mask and fire and lens
* Igos                       | x Elegy | Elegy of Emptiness | Castle and fire and Mirror_Shield and Powder_Keg and Goron_Mask and lens | song
! Well | lens and Gibdo_Mask and bottle and Magic_Beans and Bow and Hookshot and blast
! Castle | Mirror_Shield or light
> Stone Tower | Elegy_of_Emptiness and Hookshot and Goron_Mask and Zora_Mask

@ Stone Tower
* Inverted Stone Tower Chest 1 | c 59 1D | Silver Rupee | light and beans
* Inverted Stone Tower Chest 2 | c 59 1E | Bombchus (20) | light and beans
* Inverted Stone Tower Chest 3 | c 59 1F | Magic Beans | light and beans
* Ikana Great Fairy          | x Fairy Ikana | Great Fairy's Sword | tower_fairies
> Stone Tower Temple | light and Mirror_Shield
> Stone Tower Temple Inverted | light

@ Stone Tower Temple | Stone Tower Temple
* Stone Tower Temple Map Chest | c 16 1D | Map | Key(1)
* Stone Tower Temple Compass Chest | c 16 1C | Compass | Key(1)
* Stone Tower Temple Key Chest 1 | c 16 01 | Small Key
* Stone Tower Temple Key Chest 2 | c 16 02 | Small Key | Key(1) and Deku_Mask
* Stone Tower Temple Key Chest 3 | c 16 04 | Small Key | Key(1) and Deku_Mask
* Stone Tower Temple Key Chest 4 | c 16 05 | Small Key
* Stone Tower Temple Light Arrow Chest | c 16 1B | Light Arrows | Key(4)
* Stone Tower Temple Fairy 1 | f 16 1 12 | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and blast | stray
* Stone Tower Temple Fairy 2 | f 16 1 16 | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and blast | stray
* Stone Tower Temple Fairy 3 | f 16 1 0C | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and blast | stray
* Stone Tower Temple Fairy 4 | f 16 1 18 | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and blast | stray
* Stone Tower Temple Fairy 5 | f 16 1 17 | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and blast | stray
* Stone Tower Temple Fairy 6 | f 16 1 15 | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and blast | stray
* Stone Tower Temple Fairy 7 | f 16 1 0F | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and blast | stray
* Stone Tower Temple Fairy 8 | f 16 1 0B | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and blast | stray
* Stone Tower Temple Fairy 9 | f 16 1 14 | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and blast | stray
* Stone Tower Temple Fairy 10 | f 16 1 0D | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and blast | stray
* Stone Tower Temple Fairy 11 | f 16 1 19 | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and blast | stray
! Tower_Keys | Key(4)

@ Stone Tower Temple Inverted | Stone Tower Temple
* Stone Tower Temple Inverted Fairy 1 | f 16 1 10 | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and Mirror_Shield and blast | stray
* Stone Tower Temple Inverted Fairy 2 | f 16 1 0E | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and Mirror_Shield and blast | stray
* Stone Tower Temple Inverted Fairy 3 | f 16 1 13 | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and Mirror_Shield and blast | stray
* Stone Tower Temple Inverted Fairy 4 | f 16 1 11 | Stone Tower Stray Fairy | Key(4) and fire and Deku_Mask and Mirror_Shield and blast | stray
* Stone Tower Temple Giant's Mask Chest | c 16 1A | Giant's Mask | Deku_Mask and Key(4)
* Stone Tower Temple Boss Key Chest | c 16 1E | Boss Key | Deku_Mask and Key(4)
* Twinmold's Heart           | g 36 0D | Heart Container | Deku_Mask and Key(4) and Boss_Key and Giants_Mask and Magic
* Twinmold                   | g 58 | Twinmold's Remains | Deku_Mask and Key(4) and Boss_Key and Giants_Mask and Magic | reward
! Stone_Tower_Clear | Deku_Mask and Key(4) and Boss_Key and Giants_Mask and Magic
"""
