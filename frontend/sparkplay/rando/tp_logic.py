"""Twilight Princess: its places, how they hang together, and what it takes (rules.py).

Which places there are, and much of what it takes to get to them, was worked out by the Twilight
Princess Randomizer's generator (MIT, Copyright (c) 2023 zsrtp; see THIRD-PARTY.md)."""

TEXT = """
= bow | Bow and Arrows
= bombs | Bomb_Bag and Bombs_for_Sale
= water_bombs | Bomb_Bag and Water_Bombs_for_Sale
= smash | Ball_and_Chain or bombs
= launch | (Boomerang or bow) and bombs
= webs | Lantern or bombs or Ball_and_Chain
= ranged | Ball_and_Chain or Slingshot or bow or Boomerang or Clawshot
= bottle | Lantern and (Bottle or Bottle_of_Milk or Bottle_of_Lantern_Oil or Bottle_of_Fairy_Tears)
= fight | Sword or Ball_and_Chain or bow or Spinner or Shadow_Crystal or bombs
= hit | Sword or Ball_and_Chain or bow or Spinner or Shadow_Crystal
= hurt | Sword or Ball_and_Chain or bow or Shadow_Crystal or bombs
= strong | Sword or Ball_and_Chain or Shadow_Crystal
= small_fry | Sword or Ball_and_Chain or bow or Spinner or Slingshot or Clawshot or bombs
= big_bulblin | strong or (Bow(3) and Arrows)
= cage | Sword or Iron_Boots or Spinner or Ball_and_Chain or Shadow_Crystal or bombs or bow or Clawshot
= pull_down | bow or Clawshot or Boomerang or Slingshot

@ Start
> Ordon Ranch

@ Arbiter's Grounds Entrance | Arbiter's Grounds
> Outside Arbiter's Grounds
> Arbiter's Grounds Lobby | Arbiters_Grounds_Small_Key and Lantern
* Arbiter's Grounds Entrance Chest | c 18 17 | Small Key | Shadow_Crystal or Sword or smash

@ Arbiter's Grounds Lobby | Arbiter's Grounds
> Arbiter's Grounds Entrance
> Arbiter's Grounds After Poe Gate | Shadow_Crystal and Clawshot and hurt and fight and hit and smash and Arbiters_Grounds_Small_Key(4)
* Arbiter's Grounds Torch Room East Chest | c 18 13 | Piece of Heart
* Arbiter's Grounds Torch Room West Chest | c 18 12 | Map
* Arbiter's Grounds Torch Room Poe | p 18 1E | Poe Soul | Shadow_Crystal | poe
* Arbiter's Grounds East Lower Turnable Redead Chest | c 18 6 | Small Key | Shadow_Crystal
* Arbiter's Grounds East Upper Turnable Chest | c 18 4 | Compass | Arbiters_Grounds_Small_Key(2)
* Arbiter's Grounds East Upper Turnable Redead Chest | c 18 5 | Small Key | (fight or Iron_Boots) and Arbiters_Grounds_Small_Key(2)
* Arbiter's Grounds Ghoul Rat Room Chest | c 18 15 | Small Key | hit and fight and hurt and Arbiters_Grounds_Small_Key(3)
* Arbiter's Grounds East Turning Room Poe | p 18 1F | Poe Soul | Shadow_Crystal and Clawshot | poe
* Arbiter's Grounds Hidden Wall Poe | p 18 20 | Poe Soul | Shadow_Crystal and hurt and Arbiters_Grounds_Small_Key(3) | poe
* Arbiter's Grounds West Small Chest Behind Block | c 18 19 | Red Rupee
* Arbiter's Grounds West Chandelier Chest | c 18 3 | Red Rupee | Arbiters_Grounds_Small_Key(4) and Shadow_Crystal
* Arbiter's Grounds West Stalfos West Chest | c 18 11 | Bombs (5) | Arbiters_Grounds_Small_Key(4) and hurt and fight and hit and Shadow_Crystal
* Arbiter's Grounds West Stalfos Northeast Chest | c 18 10 | Bombs (5) | Arbiters_Grounds_Small_Key(4) and hurt and fight and hit and Shadow_Crystal
* Arbiter's Grounds West Poe | p 18 21 | Poe Soul | Shadow_Crystal and smash and Arbiters_Grounds_Small_Key(4) and hurt and fight and hit | poe

@ Arbiter's Grounds After Poe Gate | Arbiter's Grounds
> Arbiter's Grounds Lobby
> Arbiter's Grounds Boss Room | Spinner and Arbiters_Grounds_Boss_Key
* Arbiter's Grounds Big Key Chest | c 18 14 | Boss Key | Arbiters_Grounds_Small_Key(5) and Clawshot and Spinner and smash
* Arbiter's Grounds North Turning Room Chest | c 18 18 | Small Key | Clawshot
* Arbiter's Grounds Death Sword Chest | c 1a b | Spinner | Sword and Shadow_Crystal and Clawshot and hit and smash and Arbiters_Grounds_Small_Key(5)
* Arbiter's Grounds Spinner Room First Small Chest | c 18 1c | Bombs (10) | Clawshot and Spinner and hit and smash and Arbiters_Grounds_Small_Key(5)
* Arbiter's Grounds Spinner Room Second Small Chest | c 18 1b | Red Rupee | Clawshot and Spinner and hit and smash and Arbiters_Grounds_Small_Key(5)
* Arbiter's Grounds Spinner Room Lower Central Small Chest | c 18 1d | Yellow Rupee | Clawshot and Spinner and hit and smash and Arbiters_Grounds_Small_Key(5)
* Arbiter's Grounds Spinner Room Stalfos Alcove Chest | c 18 1a | Piece of Heart | Clawshot and Spinner and hit and smash and Arbiters_Grounds_Small_Key(5)
* Arbiter's Grounds Spinner Room Lower North Chest | c 18 1e | Yellow Rupee | Clawshot and Spinner and hit and smash and Arbiters_Grounds_Small_Key(5)

@ Arbiter's Grounds Boss Room | Arbiter's Grounds
> Mirror Chamber Lower | Spinner and Sword
! Been to Arbiters Grounds Boss Room
* Arbiter's Grounds Stallord Heart Container | g 19 22 | Heart Container | Spinner and Sword
! Stallord Beaten | Spinner and Sword
* Arbiter's Grounds Dungeon Reward | r 1 0 | Mirror Shard | Spinner and Sword | reward

@ City in the Sky Boss Room | City in the Sky
> City in the Sky Entrance | Clawshot(2) and Sword(2) and Iron_Boots
* City in the Sky Argorok Heart Container | g d 22 | Heart Container | Clawshot(2) and Sword(2) and Iron_Boots
! Argorok Beaten | Clawshot(2) and Sword(2) and Iron_Boots
* City in the Sky Dungeon Reward | r 1 3 | Mirror Shard | Clawshot(2) and Sword(2) and Iron_Boots | reward

@ City in the Sky Central Tower Second Floor | City in the Sky
> City in the Sky West Wing | Clawshot(2)
> City in the Sky Lobby | Clawshot and Iron_Boots and Shadow_Crystal
! Been to City in The Sky Central Tower Second Floor
* City in the Sky Central Outside Ledge Chest | c c 18 | Red Rupee | strong and ranged and hit and Shadow_Crystal
* City in the Sky Central Outside Poe Island Chest | c c c | Purple Rupee | strong and ranged and hit and Shadow_Crystal
* City in the Sky Big Key Chest | c c d | Boss Key | strong and ranged and hit and Shadow_Crystal and (Clawshot or Iron_Boots)
* City in the Sky Chest Below Big Key Chest | c c e | Red Rupee | fight
* City in the Sky Poe Above Central Fan | p c 55 | Poe Soul | Shadow_Crystal and ranged | poe

@ City in the Sky East Wing | City in the Sky
> City in the Sky Lobby
* City in the Sky East First Wing Chest After Fans | c c 2 | Map | Clawshot
* City in the Sky East Wing Lower Level Chest | c c 4 | Compass | Clawshot(2) and strong and fight and Boomerang
* City in the Sky East Tile Worm Small Chest | c c 13 | Yellow Rupee | Clawshot
* City in the Sky East Wing After Dinalfos Alcove Chest | c c 12 | Red Rupee | Clawshot and fight and Boomerang and strong
* City in the Sky East Wing After Dinalfos Ledge Chest | c c 1a | Purple Rupee | Clawshot and fight and Boomerang and strong
* City in the Sky Aeralfos Chest | c e 0 | Clawshot | Clawshot and strong and Iron_Boots and fight and Boomerang

@ City in the Sky Entrance | City in the Sky
> Lake Hylia
> City in the Sky Lobby | Clawshot
! Bombs for Sale
* City in the Sky Underwater West Chest | c c 3 | Water Bombs (15) | Iron_Boots
* City in the Sky Underwater East Chest | c c 1b | Red Rupee | Iron_Boots

@ City in the Sky Lobby | City in the Sky
> City in the Sky Entrance
> City in the Sky East Wing | Spinner and City_in_the_Sky_Small_Key
> City in the Sky West Wing | Clawshot and Spinner or Clawshot(2)
> City in the Sky North Wing | Clawshot(2) and fight and hit and Shadow_Crystal and Iron_Boots
> City in the Sky Central Tower Second Floor | Been_to_City_in_The_Sky_Central_Tower_Second_Floor and Clawshot and Iron_Boots

@ City in the Sky North Wing | City in the Sky
> City in the Sky Lobby
> City in the Sky Boss Room | Clawshot(2) and Clawshot and strong and City_in_the_Sky_Boss_Key
* City in the Sky Chest Behind North Fan | c c 11 | Purple Rupee | Clawshot(2)

@ City in the Sky West Wing | City in the Sky
> City in the Sky Lobby | Clawshot(2)
> City in the Sky Central Tower Second Floor | Clawshot(2)
* City in the Sky West Wing First Chest | c c 5 | Small Key
* City in the Sky West Wing Baba Balcony Chest | c c 15 | Arrows (20) | Clawshot(2)
* City in the Sky West Wing Narrow Ledge Chest | c c 16 | Red Rupee | Clawshot(2)
* City in the Sky West Wing Tile Worm Chest | c c 14 | Bombs (10) | Clawshot(2)
* City in the Sky Baba Tower Top Small Chest | c c 7 | Yellow Rupee | fight and Clawshot(2)
* City in the Sky Baba Tower Narrow Ledge Chest | c c 17 | Red Rupee | fight and Clawshot(2)
* City in the Sky Baba Tower Alcove Chest | c c 6 | Piece of Heart | fight and Clawshot(2)
* City in the Sky West Garden Corner Chest | c c f | Red Rupee | Clawshot(2)
* City in the Sky West Garden Lone Island Chest | c c 19 | Purple Rupee | Clawshot(2)
* City in the Sky West Garden Lower Chest | c c b | Bombs (5) | Clawshot(2)
* City in the Sky West Garden Ledge Chest | c c 9 | Piece of Heart | Clawshot(2)
* City in the Sky Garden Island Poe | p c 54 | Poe Soul | Shadow_Crystal and Clawshot(2) | poe

@ Forest Temple Boss Room | Forest Temple
> South Faron Woods | launch or (Boomerang and (strong or bombs))
* Forest Temple Diababa Heart Container | g 7 22 | Heart Container | launch or (Boomerang and (strong or bombs))
! Diababa Beaten | launch or (Boomerang and (strong or bombs))
* Forest Temple Dungeon Reward | r 0 0 | Fused Shadow | launch or (Boomerang and (strong or bombs)) | reward

@ Forest Temple Lobby | Forest Temple
> Forest Temple Entrance
> Forest Temple West Wing | webs and (Forest_Temple_Small_Key(2) and (fight or Slingshot) or Clawshot)
> Ook | Lantern and ranged and (fight or Slingshot) and cage and Forest_Temple_Small_Key(4)
> Forest Temple Boss Room | Forest_Temple_Boss_Key and Boomerang and (cage and Lantern and webs and Boomerang and (fight or Slingshot) and Forest_Temple_Small_Key(4) or Clawshot)
* Forest Temple Second Monkey Under Bridge Chest | c 6 9 | Yellow Rupee | Forest_Temple_Small_Key(4)
* Forest Temple Big Key Chest | c 6 26 | Boss Key | Boomerang
* Forest Temple East Water Cave Chest | c 6 1a | Yellow Rupee
* Forest Temple Central Chest Behind Stairs | c 6 25 | Red Rupee | Boomerang
* Forest Temple Central North Chest | c 6 27 | Map | Lantern
* Forest Temple Central Chest Hanging From Web | c 6 14 | Compass | Clawshot or bow or Boomerang or Ball_and_Chain
* Forest Temple Windless Bridge Chest | c 6 4 | Small Key
* Forest Temple North Deku Like Chest | c 6 2 | Small Key | Boomerang
* Forest Temple East Tile Worm Chest | c 6 1 | Red Rupee | fight and Boomerang and ranged and Forest_Temple_Small_Key(4)

@ Forest Temple Entrance | Forest Temple
> North Faron Woods
> Forest Temple Lobby | ranged and (fight or Slingshot) and cage
* Forest Temple Entrance Vines Chest | c 6 7 | Yellow Rupee | ranged

@ Forest Temple West Wing | Forest Temple
> Forest Temple Lobby
> Ook | Boomerang
* Forest Temple West Deku Like Chest | c 6 1f | Piece of Heart | ranged
* Forest Temple Totem Pole Chest | c 6 19 | Small Key
* Forest Temple West Tile Worm Room Vines Chest | c 6 18 | Red Rupee
* Forest Temple West Tile Worm Chest Behind Stairs | c 6 13 | Piece of Heart | Boomerang
* Forest Temple Big Baba Key | g 6 20 | Small Key | fight and ranged

@ Ook | Forest Temple
> Forest Temple West Wing | hurt and Boomerang
* Forest Temple Gale Boomerang | g 8 40 | Boomerang | hurt

@ Goron Mines Boss Room | Goron Mines
> Kakariko Elde Inn | bow and Iron_Boots and Sword
* Goron Mines Fyrus Heart Container | g 4 22 | Heart Container | bow and Iron_Boots and Sword
! Fyrus Beaten | bow and Iron_Boots and Sword
* Goron Mines Dungeon Reward | r 0 1 | Fused Shadow | bow and Iron_Boots and Sword | reward

@ Goron Mines Crystal Switch Room | Goron Mines
> Goron Mines Magnet Room
> Goron Mines North Wing | (Iron_Boots and Sword or bow) and Goron_Mines_Small_Key(2)
* Goron Mines Crystal Switch Room Underwater Chest | c 3 10 | Small Key | Iron_Boots
* Goron Mines Crystal Switch Room Small Chest | c 3 1c | Red Rupee | Iron_Boots
* Goron Mines After Crystal Switch Room Magnet Wall Chest | c 3 9 | Piece of Heart | Iron_Boots

@ Goron Mines Entrance | Goron Mines
> Death Mountain Sumo Hall Goron Mines Tunnel
> Goron Mines Magnet Room | Iron_Boots and (Shadow_Crystal or Sword or smash)
* Goron Mines Entrance Chest | c 3 1b | Red Rupee | Iron_Boots and (Shadow_Crystal or Sword or smash)

@ Goron Mines Lower West Wing | Goron Mines
> Goron Mines Magnet Room
* Goron Mines Magnet Maze Chest | c 3 14 | Piece of Heart | Iron_Boots
* Goron Mines Gor Amato Chest | c 3 11 | Map | Iron_Boots
* Goron Mines Gor Amato Small Chest | c 3 18 | Red Rupee | Iron_Boots
* Goron Mines Gor Amato Key Shard | g 3 f9 | Goron Mines Key Shard | Iron_Boots

@ Goron Mines Magnet Room | Goron Mines
> Goron Mines Entrance
> Goron Mines Lower West Wing | Goron_Mines_Small_Key
> Goron Mines Crystal Switch Room | Goron_Mines_Small_Key and Iron_Boots
* Goron Mines Main Magnet Room Bottom Chest | c 3 b | Small Key
* Goron Mines Main Magnet Room Top Chest | c 3 1e | Purple Rupee | bow and Iron_Boots and (Sword or Shadow_Crystal or (bow and bombs)) and Goron_Mines_Small_Key(3)

@ Goron Mines North Wing | Goron Mines
> Goron Mines Crystal Switch Room
> Goron Mines Upper East Wing | Goron_Mines_Small_Key(3)
> Goron Mines Boss Room | bow and Iron_Boots and fight and Goron_Mines_Key_Shard(3)
* Goron Mines Outside Beamos Chest | c 3 f | Small Key
* Goron Mines Outside Underwater Chest | c 3 15 | Purple Rupee | (Sword or water_bombs) and Iron_Boots
* Goron Mines Outside Clawshot Chest | c 3 e | Purple Rupee | Clawshot and (bow or Slingshot)

@ Goron Mines Upper East Wing | Goron Mines
> Goron Mines North Wing
> Goron Mines Magnet Room | Iron_Boots and (Sword or Shadow_Crystal or (bow and bombs)) and bow
* Goron Mines Gor Ebizo Chest | c 3 19 | Yellow Rupee
* Goron Mines Chest Before Dangoro | c 3 d | Yellow Rupee | Iron_Boots
* Goron Mines Gor Ebizo Key Shard | g 3 fa | Goron Mines Key Shard
* Goron Mines Dangoro Chest | c 3 6 | Bow | Iron_Boots and (Sword or Shadow_Crystal or (bow and bombs))
* Goron Mines Beamos Room Chest | c 3 c | Compass | Iron_Boots and (Sword or Shadow_Crystal or (bow and bombs)) and bow
* Goron Mines Gor Liggs Chest | c 3 1a | Purple Rupee | Iron_Boots and (Sword or Shadow_Crystal or (bow and bombs)) and bow
* Goron Mines Gor Liggs Key Shard | g 3 fd | Goron Mines Key Shard | Iron_Boots and (Sword or Shadow_Crystal or (bow and bombs)) and bow

@ Ganondorf Castle | Hyrule Castle
> Hyrule Castle Tower Climb
! Won | Shadow_Crystal and Sword(3) and Hidden_Skill

@ Hyrule Castle Entrance | Hyrule Castle
> Castle Town North Inside Barrier
> Hyrule Castle Main Hall | Hyrule_Castle_Small_Key
> Hyrule Castle Outside West Wing | big_bulblin or bombs
> Hyrule Castle Outside East Wing | big_bulblin or bombs

@ Hyrule Castle Graveyard | Hyrule Castle
> Hyrule Castle Outside East Wing | Shadow_Crystal
* Hyrule Castle Graveyard Grave Switch Room Right Chest | c 14 1e | Orange Rupee | smash
* Hyrule Castle Graveyard Grave Switch Room Front Left Chest | c 14 21 | Green Rupee | smash
* Hyrule Castle Graveyard Grave Switch Room Back Left Chest | c 14 22 | Red Rupee | smash
* Hyrule Castle Graveyard Owl Statue Chest | c 14 7 | Small Key | smash and Lantern and Dominion_Rod(2)

@ Hyrule Castle Main Hall | Hyrule Castle
> Hyrule Castle Entrance
> Hyrule Castle Above Lantern Staircase | (fight or Slingshot) and hurt and Clawshot(2) and Sword and Boomerang
* Hyrule Castle Main Hall Northeast Chest | c 14 8 | Compass | (fight or Slingshot) and hurt and Clawshot

@ Hyrule Castle Outside East Wing | Hyrule Castle
> Hyrule Castle Entrance
> Hyrule Castle Graveyard | Shadow_Crystal
* Hyrule Castle East Wing Boomerang Puzzle Chest | c 14 4 | Map | Boomerang
* Hyrule Castle East Wing Balcony Chest | c 14 b | Yellow Rupee | Boomerang

@ Hyrule Castle Outside West Wing | Hyrule Castle
> Hyrule Castle Entrance
* Hyrule Castle West Courtyard North Small Chest | c 14 9 | Red Rupee | fight or Slingshot
* Hyrule Castle West Courtyard Central Small Chest | c 14 5 | Red Rupee | fight or Slingshot
* Hyrule Castle King Bulblin Key | g 14 20 | Small Key | big_bulblin

@ Hyrule Castle Above Lantern Staircase | Hyrule Castle
> Hyrule Castle Main Hall | Sword
> Hyrule Castle After Double Dinalfos | Lantern and strong
> Hyrule Castle After Double Darknuts | bow and hurt and Sword
* Hyrule Castle Lantern Staircase Chest | c 14 19 | Purple Rupee | Sword

@ Hyrule Castle After Double Dinalfos | Hyrule Castle
> Hyrule Castle Main Hall
> Hyrule Castle Above Lantern Staircase
> Hyrule Castle Third Floor Balcony

@ Hyrule Castle After Double Darknuts | Hyrule Castle
> Hyrule Castle Main Hall
> Hyrule Castle Above Lantern Staircase
> Hyrule Castle Third Floor Balcony
* Hyrule Castle Main Hall Southwest Chest | c 14 2 | Purple Rupee
* Hyrule Castle Main Hall Northwest Chest | c 14 d | Silver Rupee | Clawshot(2)

@ Hyrule Castle Third Floor Balcony | Hyrule Castle
> Hyrule Castle After Double Dinalfos | Lantern and strong
> Hyrule Castle After Double Darknuts | Sword and hurt and bow
> Hyrule Castle Tower Climb | Hyrule_Castle_Small_Key(2)
* Hyrule Castle Southeast Balcony Tower Chest | c 14 1 | Small Key | Clawshot and strong
* Hyrule Castle Big Key Chest | c 14 0 | Boss Key

@ Hyrule Castle Tower Climb | Hyrule Castle
> Hyrule Castle Third Floor Balcony
> Hyrule Castle Treasure Room | Hyrule_Castle_Small_Key(3) and Spinner and Clawshot(2) and Sword and hurt
> Ganondorf Castle | Spinner and Clawshot(2) and Sword and hurt and Hyrule_Castle_Boss_Key

@ Hyrule Castle Treasure Room | Hyrule Castle
> Hyrule Castle Tower Climb
* Hyrule Castle Treasure Room Eighth Small Chest | c 14 1c | Blue Rupee
* Hyrule Castle Treasure Room Seventh Small Chest | c 14 1b | Yellow Rupee
* Hyrule Castle Treasure Room Sixth Small Chest | c 14 1a | Red Rupee
* Hyrule Castle Treasure Room Fifth Small Chest | c 14 16 | Water Bombs (15)
* Hyrule Castle Treasure Room Fourth Small Chest | c 14 17 | Arrows (20)
* Hyrule Castle Treasure Room Third Small Chest | c 14 15 | Bombs (20)
* Hyrule Castle Treasure Room Second Small Chest | c 14 1d | Green Rupee
* Hyrule Castle Treasure Room First Small Chest | c 14 23 | Arrows (30)
* Hyrule Castle Treasure Room Fifth Chest | c 14 13 | Purple Rupee
* Hyrule Castle Treasure Room Fourth Chest | c 14 12 | Bomblings (10)
* Hyrule Castle Treasure Room Third Chest | c 14 11 | Silver Rupee
* Hyrule Castle Treasure Room Second Chest | c 14 10 | Seeds (50)
* Hyrule Castle Treasure Room First Chest | c 14 f | Orange Rupee

@ Lakebed Temple Boss Room | Lakebed Temple
> Lake Hylia | Zora_Armor and Iron_Boots and Sword and Clawshot
* Lakebed Temple Morpheel Heart Container | g 1 22 | Heart Container | Zora_Armor and Iron_Boots and Sword and Clawshot
! Morpheel Beaten | Zora_Armor and Iron_Boots and Sword and Clawshot
* Lakebed Temple Dungeon Reward | r 0 2 | Fused Shadow | Zora_Armor and Iron_Boots and Sword and Clawshot | reward

@ Lakebed Temple Central Room | Lakebed Temple
> Lakebed Temple Entrance
> Lakebed Temple East Wing Second Floor | Lakebed_Temple_Small_Key
> Lakebed Temple West Wing | Lakebed_Temple_Small_Key(3) and smash and Clawshot
> Lakebed Temple Boss Room | Lakebed_Temple_Small_Key(3) and launch and Clawshot and Lakebed_Temple_Boss_Key
* Lakebed Temple Central Room Small Chest | c 0 1 | Arrows (20)
* Lakebed Temple Central Room Chest | c 0 11 | Map
* Lakebed Temple Chandelier Chest | c 0 5 | Piece of Heart | Clawshot
* Lakebed Temple Central Room Spire Chest | c 0 10 | Red Rupee | Lakebed_Temple_Small_Key(3) and Iron_Boots and launch
* Lakebed Temple East Lower Waterwheel Stalactite Chest | c 0 6 | Small Key | launch
* Lakebed Temple East Lower Waterwheel Bridge Chest | c 0 8 | Piece of Heart | Clawshot and Lakebed_Temple_Small_Key(3) and launch
* Lakebed Temple Before Deku Toad Alcove Chest | c 0 2 | Small Key | Lakebed_Temple_Small_Key(3) and (launch or (Clawshot and smash))
* Lakebed Temple Before Deku Toad Underwater Left Chest | c 0 f | Red Rupee | Zora_Armor and Iron_Boots and Lakebed_Temple_Small_Key(3) and (launch or (Clawshot and smash))
* Lakebed Temple Before Deku Toad Underwater Right Chest | c 0 e | Water Bombs (5) | Zora_Armor and Iron_Boots and Lakebed_Temple_Small_Key(3) and (launch or (Clawshot and smash))
* Lakebed Temple Deku Toad Chest | c 2 0 | Clawshot | hurt and Lakebed_Temple_Small_Key(3) and Zora_Armor and Iron_Boots and water_bombs and (launch or (Clawshot and smash))

@ Lakebed Temple East Wing Second Floor | Lakebed Temple
> Lakebed Temple Central Room
* Lakebed Temple East Second Floor Southwest Chest | c 0 18 | Water Bombs (5)
* Lakebed Temple East Second Floor Southeast Chest | c 0 a | Small Key | launch or (Clawshot and smash)
* Lakebed Temple East Water Supply Small Chest | c 0 1b | Water Bombs (10) | Lakebed_Temple_Small_Key(3) and (Clawshot or launch) and smash and Iron_Boots
* Lakebed Temple East Water Supply Clawshot Chest | c 0 b | Purple Rupee | Lakebed_Temple_Small_Key(3) and Clawshot and smash and Iron_Boots

@ Lakebed Temple Entrance | Lakebed Temple
> Lake Hylia Lakebed Temple Entrance
> Lakebed Temple Central Room | Zora_Armor and launch
* Lakebed Temple Lobby Left Chest | c 0 1c | Arrows (20) | Zora_Armor
* Lakebed Temple Lobby Rear Chest | c 0 1d | Water Bombs (10) | Zora_Armor
* Lakebed Temple Stalactite Room Chest | c 0 3 | Water Bombs (10) | launch and Zora_Armor

@ Lakebed Temple West Wing | Lakebed Temple
> Lakebed Temple Central Room
* Lakebed Temple West Lower Small Chest | c 0 1e | Water Bombs (10) | Clawshot
* Lakebed Temple West Second Floor Central Small Chest | c 0 13 | Red Rupee | Clawshot
* Lakebed Temple Underwater Maze Small Chest | c 0 12 | Water Bombs (5) | Zora_Armor and Clawshot and launch
* Lakebed Temple Big Key Chest | c 0 c | Boss Key | Clawshot and water_bombs and Zora_Armor and launch and Iron_Boots
* Lakebed Temple West Second Floor Southwest Underwater Chest | c 0 19 | Red Rupee | Clawshot and Iron_Boots and launch
* Lakebed Temple West Second Floor Northeast Chest | c 0 d | Water Bombs (15) | Clawshot and launch
* Lakebed Temple West Second Floor Southeast Chest | c 0 7 | Red Rupee | Clawshot and launch
* Lakebed Temple West Water Supply Small Chest | c 0 15 | Water Bombs (10) | Clawshot and launch and Iron_Boots
* Lakebed Temple West Water Supply Chest | c 0 14 | Compass | Clawshot and launch and Iron_Boots

@ Palace of Twilight East Wing | Palace of Twilight
> Mirror Chamber Upper
> Palace of Twilight Central First Room | Sword(4)
* Palace of Twilight Collect Both Sols | g f 49 | Sword | (Shadow_Crystal or Sword) and Clawshot and Palace_of_Twilight_Small_Key(7)
* Palace of Twilight West Wing First Room Central Chest | c f 4 | Small Key | Shadow_Crystal or Sword
* Palace of Twilight West Wing Chest Behind Wall of Darkness | c f 1e | Piece of Heart | Sword(4) and Clawshot
* Palace of Twilight West Wing Second Room Central Chest | c f 5 | Small Key | Palace_of_Twilight_Small_Key(6) and (Shadow_Crystal or Sword) and Clawshot
* Palace of Twilight West Wing Second Room Lower South Chest | c f 3 | Compass | Palace_of_Twilight_Small_Key(6) and (Shadow_Crystal or Sword) and Clawshot
* Palace of Twilight West Wing Second Room Southeast Chest | c f 19 | Orange Rupee | Palace_of_Twilight_Small_Key(6) and (Shadow_Crystal or Sword) and Clawshot(2)
* Palace of Twilight East Wing First Room North Small Chest | c f 24 | Purple Rupee | Clawshot or Sword(4)
* Palace of Twilight East Wing First Room Zant Head Chest | c f 6 | Small Key | (Shadow_Crystal or Sword) and (Clawshot or Sword(4))
* Palace of Twilight East Wing First Room East Alcove Chest | c f 0 | Piece of Heart | Sword(4) or ((Shadow_Crystal or Sword) and Clawshot and Palace_of_Twilight_Small_Key(7))
* Palace of Twilight East Wing First Room West Alcove Chest | c f 1b | Purple Rupee | Sword(4) or ((Shadow_Crystal or Sword) and Clawshot and Palace_of_Twilight_Small_Key(7))
* Palace of Twilight East Wing Second Room Northeast Chest | c f 1c | Purple Rupee | (Shadow_Crystal or Sword) and Clawshot(2) and Palace_of_Twilight_Small_Key(6)
* Palace of Twilight East Wing Second Room Northwest Chest | c f 1d | Purple Rupee | (Shadow_Crystal or Sword) and Clawshot and Palace_of_Twilight_Small_Key(6)
* Palace of Twilight East Wing Second Room Southwest Chest | c f 21 | Map | (Shadow_Crystal or Sword) and Clawshot(2) and Palace_of_Twilight_Small_Key(6)
* Palace of Twilight East Wing Second Room Southeast Chest | c f 7 | Small Key | (Shadow_Crystal or Sword) and Clawshot(2) and Palace_of_Twilight_Small_Key(6)

@ Palace of Twilight Central First Room | Palace of Twilight
> Palace of Twilight East Wing
> Palace of Twilight Outside Room | Palace_of_Twilight_Small_Key(5) and Sword(4)
* Palace of Twilight Central First Room Chest | c f 16 | Small Key | (Shadow_Crystal or Sword) and Sword(4)

@ Palace of Twilight Outside Room | Palace of Twilight
> Palace of Twilight Central First Room
> Palace of Twilight North Tower | Palace_of_Twilight_Small_Key(6)
* Palace of Twilight Big Key Chest | c f 17 | Boss Key | Sword(4) and Clawshot(2) and (Shadow_Crystal or Sword)
* Palace of Twilight Central Outdoor Chest | c f 18 | Small Key | Shadow_Crystal or Sword

@ Palace of Twilight North Tower | Palace of Twilight
> Palace of Twilight Outside Room
> Palace of Twilight Boss Room | (Shadow_Crystal or Sword) and Sword(4) and Palace_of_Twilight_Boss_Key and Clawshot and Palace_of_Twilight_Small_Key(7)
* Palace of Twilight Central Tower Chest | c f 1a | Small Key | (Shadow_Crystal or Sword) and Sword(4) and Clawshot

@ Palace of Twilight Boss Room | Palace of Twilight
> Palace of Twilight East Wing | Sword(3) and Boomerang and Clawshot and Ball_and_Chain and Iron_Boots and Zora_Armor
* Palace of Twilight Zant Heart Container | i 10 80 | Heart Container | Sword(3) and Boomerang and Clawshot and Ball_and_Chain and Iron_Boots and Zora_Armor
! Zant Beaten | Sword(3) and Boomerang and Clawshot and Ball_and_Chain and Iron_Boots and Zora_Armor

@ Snowpeak Ruins Yeto and Yeta | Snowpeak Ruins
> Snowpeak Summit Lower
> Snowpeak Ruins Caged Freezard Room | Ordon_Goat_Cheese
> Snowpeak Ruins West Courtyard | Ordon_Pumpkin
> Snowpeak Ruins East Courtyard | Shadow_Crystal or Ball_and_Chain
* Snowpeak Ruins Lobby Chandelier Chest | c 1b 15 | Piece of Heart | Snowpeak_Ruins_Small_Key(3) and Ordon_Goat_Cheese and Ball_and_Chain and Shadow_Crystal
* Snowpeak Ruins Lobby West Armor Chest | c 1b 17 | Red Rupee | Ball_and_Chain
* Snowpeak Ruins Lobby East Armor Chest | c 1b 16 | Yellow Rupee | Ball_and_Chain
* Snowpeak Ruins Lobby Armor Poe | p 1b 15 | Poe Soul | Shadow_Crystal and Ball_and_Chain | poe
* Snowpeak Ruins Lobby Poe | p 1b 72 | Poe Soul | Shadow_Crystal | poe
* Snowpeak Ruins Mansion Map | g 1b 23 | Map

@ Snowpeak Ruins Boss Room | Snowpeak Ruins
> Snowpeak Summit Lower | Ball_and_Chain
* Snowpeak Ruins Blizzeta Heart Container | g 1c 22 | Heart Container | Ball_and_Chain
! Blizzeta Beaten | Ball_and_Chain
* Snowpeak Ruins Dungeon Reward | r 1 1 | Mirror Shard | Ball_and_Chain | reward

@ Snowpeak Ruins Caged Freezard Room | Snowpeak Ruins
> Snowpeak Ruins Yeto and Yeta
> Snowpeak Ruins Second Floor Mini Freezard Room | Ball_and_Chain and Snowpeak_Ruins_Small_Key(3)
> Snowpeak Ruins Wooden Beam Room | Ball_and_Chain
> Snowpeak Ruins West Courtyard | Snowpeak_Ruins_Small_Key(2)
> Snowpeak Ruins Caged Freezard Room Lower | smash

@ Snowpeak Ruins Caged Freezard Room Lower | Snowpeak Ruins
> Snowpeak Ruins Caged Freezard Room | Clawshot
* Snowpeak Ruins Broken Floor Chest | c 1b 19 | Piece of Heart | Ball_and_Chain

@ Snowpeak Ruins Chapel | Snowpeak Ruins
> Snowpeak Ruins West Courtyard | Sword or Ball_and_Chain or Spinner or Shadow_Crystal or bombs
> Snowpeak Ruins Boss Room | Snowpeak_Ruins_Boss_Key
* Snowpeak Ruins Chapel Chest | c 1b b | Boss Key | Sword or Ball_and_Chain or Spinner or Shadow_Crystal or bombs

@ Snowpeak Ruins Darkhammer Room | Snowpeak Ruins
> Snowpeak Ruins West Courtyard | hurt
* Snowpeak Ruins Ball and Chain | g 1d 42 | Ball and Chain | hurt
* Snowpeak Ruins Chest After Darkhammer | c 1d 6 | Ordon Goat Cheese | hurt and Ball_and_Chain

@ Snowpeak Ruins East Courtyard | Snowpeak Ruins
> Snowpeak Ruins Yeto and Yeta | Shadow_Crystal or Ball_and_Chain
> Snowpeak Ruins West Courtyard | Ball_and_Chain
> Snowpeak Ruins Northeast Chilfos Room First Floor | Snowpeak_Ruins_Small_Key(4) and fight or (Snowpeak_Ruins_Small_Key(2) and Clawshot and fight)
* Snowpeak Ruins East Courtyard Buried Chest | c 1b e | Red Rupee | Shadow_Crystal
* Snowpeak Ruins East Courtyard Chest | c 1b f | Small Key

@ Snowpeak Ruins Northeast Chilfos Room First Floor | Snowpeak Ruins
> Snowpeak Ruins East Courtyard | Snowpeak_Ruins_Small_Key(4)
> Snowpeak Ruins Yeto and Yeta | Sword or Ball_and_Chain or Spinner or Shadow_Crystal or bombs
* Snowpeak Ruins Ordon Pumpkin Chest | c 1b a | Ordon Pumpkin | Sword or Ball_and_Chain or Spinner or Shadow_Crystal or bombs

@ Snowpeak Ruins Northeast Chilfos Room Second Floor | Snowpeak Ruins
> Snowpeak Ruins Northeast Chilfos Room First Floor
> Snowpeak Ruins Yeto and Yeta | Ball_and_Chain
* Snowpeak Ruins Northeast Chandelier Chest | c 1b 12 | Small Key | Ball_and_Chain

@ Snowpeak Ruins Second Floor Mini Freezard Room | Snowpeak Ruins
> Snowpeak Ruins Yeto and Yeta
> Snowpeak Ruins Northeast Chilfos Room Second Floor | Ball_and_Chain and Clawshot
> Snowpeak Ruins Caged Freezard Room | Snowpeak_Ruins_Small_Key(4)
* Snowpeak Ruins Ice Room Poe | p 1b 7F | Poe Soul | Shadow_Crystal | poe

@ Snowpeak Ruins West Courtyard | Snowpeak Ruins
> Snowpeak Ruins Wooden Beam Room | smash
> Snowpeak Ruins Yeto and Yeta
> Snowpeak Ruins East Courtyard | Ball_and_Chain
> Snowpeak Ruins Chapel | Snowpeak_Ruins_Small_Key(4) and Ordon_Goat_Cheese and Ball_and_Chain and bombs
> Snowpeak Ruins Darkhammer Room | Ball_and_Chain or ((Snowpeak_Ruins_Small_Key(2) or Ordon_Goat_Cheese) and bombs)
* Snowpeak Ruins West Cannon Room Central Chest | c 1b 14 | Red Rupee | Ball_and_Chain
* Snowpeak Ruins West Cannon Room Corner Chest | c 1b 13 | Bombs (5) | smash
* Snowpeak Ruins West Courtyard Buried Chest | c 1b d | Small Key | Shadow_Crystal
* Snowpeak Ruins Courtyard Central Chest | c 1b 3 | Bombs (5) | Ball_and_Chain or (bombs and (Snowpeak_Ruins_Small_Key(2) or Ordon_Goat_Cheese))

@ Snowpeak Ruins Wooden Beam Room | Snowpeak Ruins
> Snowpeak Ruins West Courtyard | Ball_and_Chain
* Snowpeak Ruins Wooden Beam Central Chest | c 1b 1 | Red Rupee | hit or Slingshot
* Snowpeak Ruins Wooden Beam Northwest Chest | c 1b 2 | Compass | hit or Slingshot
* Snowpeak Ruins Wooden Beam Chandelier Chest | c 1b 7 | Small Key | Ordon_Goat_Cheese and Ball_and_Chain

@ Temple of Time Armos Antechamber | Temple of Time
> Temple of Time Central Mechanical Platform
* Temple of Time Armos Antechamber East Chest | c 9 4 | Small Key | fight or Clawshot
* Temple of Time Armos Antechamber North Chest | c 9 2e | Red Rupee
* Temple of Time Armos Antechamber Statue Chest | c 9 5 | Piece of Heart | Dominion_Rod

@ Temple of Time Boss Room | Temple of Time
> Sacred Grove Past | bow and Dominion_Rod
* Temple of Time Armogohma Heart Container | g a 22 | Heart Container | bow and Dominion_Rod
! Armogohma Beaten | bow and Dominion_Rod
* Temple of Time Dungeon Reward | r 1 2 | Mirror Shard | bow and Dominion_Rod | reward

@ Temple of Time Central Mechanical Platform | Temple of Time
> Temple of Time Connecting Corridors
> Temple of Time Armos Antechamber | Spinner
> Temple of Time Moving Wall Hallways | Spinner and Temple_of_Time_Small_Key(2)
* Temple of Time Poe Behind Gate | p 9 19 | Poe Soul | Shadow_Crystal and Dominion_Rod | poe

@ Temple of Time Connecting Corridors | Temple of Time
> Temple of Time Entrance
> Temple of Time Central Mechanical Platform | ranged and fight and hurt
* Temple of Time First Staircase Gohma Gate Chest | c 9 2 | Arrows (30) | fight
* Temple of Time First Staircase Window Chest | c 9 2d | Red Rupee | ranged
* Temple of Time First Staircase Armos Chest | c 9 1 | Map | (fight or Clawshot) and ranged

@ Temple of Time Crumbling Corridor | Temple of Time
> Temple of Time Entrance
> Temple of Time Boss Room | Dominion_Rod and Temple_of_Time_Boss_Key

@ Temple of Time Darknut Arena | Temple of Time
> Temple of Time Scales of Time | Sword and Dominion_Rod
* Temple of Time Darknut Chest | c b 0 | Dominion Rod | Sword

@ Temple of Time Entrance | Temple of Time
> Sacred Grove Past Behind Window
> Temple of Time Connecting Corridors | Temple_of_Time_Small_Key
> Temple of Time Crumbling Corridor | Dominion_Rod and bow and Spinner and hurt and strong and Sword and Temple_of_Time_Small_Key(3)
* Temple of Time Lobby Lantern Chest | c 9 29 | Small Key | Lantern

@ Temple of Time Floor Switch Puzzle Room | Temple of Time
> Temple of Time Scales of Time
* Temple of Time Big Key Chest | c 9 8 | Boss Key | fight and Clawshot
* Temple of Time Floor Switch Puzzle Room Upper Chest | c 9 30 | Red Rupee | Clawshot

@ Temple of Time Moving Wall Hallways | Temple of Time
> Temple of Time Central Mechanical Platform
> Temple of Time Scales of Time | bow and hurt and strong
* Temple of Time Moving Wall Beamos Room Chest | c 9 6 | Compass | bow
* Temple of Time Moving Wall Dinalfos Room Chest | c 9 c | Piece of Heart | strong and Dominion_Rod and bow

@ Temple of Time Scales of Time | Temple of Time
> Temple of Time Moving Wall Hallways
> Temple of Time Floor Switch Puzzle Room | Clawshot and Spinner
> Temple of Time Darknut Arena | hurt and small_fry and fight and Temple_of_Time_Small_Key(3)
* Temple of Time Scales Gohma Chest | c 9 2c | Purple Rupee | fight and small_fry
* Temple of Time Scales Upper Chest | c 9 2f | Red Rupee | Clawshot and Spinner
* Temple of Time Poe Above Scales | p 9 18 | Poe Soul | Shadow_Crystal and Clawshot and Spinner | poe
* Temple of Time Guillotine Chest | c 9 9 | Small Key
* Temple of Time Chest Before Darknut | c 9 2b | Purple Rupee | small_fry and fight

@ Death Mountain Near Kakariko
> Kakariko Elde Inn
> Death Mountain Trail | Iron_Boots or Fyrus_Beaten

@ Death Mountain Trail
> Death Mountain Near Kakariko
> Death Mountain Sumo Hall | Iron_Boots and (small_fry or Fyrus_Beaten)
> Death Mountain Elevator Lower | Been_to_Death_Mountain_Elevator_Lower
> Death Mountain Hot Spring | small_fry
! Been to Death Mountain Trail
* Death Mountain Alcove Chest | c 2f 16 | Piece of Heart | Fyrus_Beaten or Clawshot
* Death Mountain Trail Poe | p 2f 59 | Poe Soul | Shadow_Crystal and Fyrus_Beaten | poe

@ Death Mountain Hot Spring
> Death Mountain Trail
> Death Mountain Elevator Lower | Been_to_Death_Mountain_Elevator_Lower

@ Death Mountain Sumo Hall
> Death Mountain Trail
> Death Mountain Sumo Hall Elevator | Iron_Boots
> Death Mountain Sumo Hall Goron Mines Tunnel | Iron_Boots
! Been to Death Mountain Sumo Hall

@ Death Mountain Elevator Lower
> Death Mountain Trail
> Death Mountain Hot Spring
> Death Mountain Sumo Hall Elevator | Iron_Boots
! Hot Spring Water | bottle and (Sword or Ball_and_Chain or bow or Spinner or Slingshot or Clawshot or bombs)
! Been to Death Mountain Elevator Lower

@ Death Mountain Sumo Hall Elevator
> Death Mountain Elevator Lower | Iron_Boots
> Death Mountain Sumo Hall | Been_to_Death_Mountain_Sumo_Hall and Iron_Boots

@ Death Mountain Sumo Hall Goron Mines Tunnel
> Death Mountain Sumo Hall | Been_to_Death_Mountain_Sumo_Hall and Iron_Boots
> Goron Mines Entrance

@ Hidden Village
> Eldin Field Outside Hidden Village
> Hidden Village Impaz House | bow
! Been to Hidden Village
* Cats Hide and Seek Minigame | i 3f 8b | Piece of Heart | bow and Shadow_Crystal and Clawshot and Ilias_Charm and Been_to_Kakariko_Renados_Sanctuary
* Ilia Charm | g 3f 83 | Ilia's Charm | bow and Wooden_Statue
* Hidden Village Poe | p 3f 40 | Poe Soul | bow and Shadow_Crystal and Clawshot and Ilias_Charm and Been_to_Kakariko_Renados_Sanctuary | poe

@ Hidden Village Impaz House
> Hidden Village
* Skybook From Impaz | x Skybook From Impaz | Sky Character | Been_to_Hidden_Village and bow and Dominion_Rod | sky

@ Kakariko Gorge
> Eldin Lantern Cave | smash
> Faron Field
> Eldin Field | smash
> Kakariko Gorge Keese Grotto | Shadow_Crystal
> Kakariko Elde Inn
* Kakariko Gorge Owl Statue Chest | c 38 4 | Orange Rupee | Dominion_Rod(2)
* Kakariko Gorge Double Clawshot Chest | c 38 5 | Piece of Heart | Clawshot(2)
* Kakariko Gorge Spire Heart Piece | i 38 82 | Piece of Heart | Clawshot or Boomerang
* Kakariko Gorge Owl Statue Sky Character | x Kakariko Gorge Owl Statue Sky Character | Sky Character | Dominion_Rod(2) | sky
* Kakariko Gorge Male Pill Bug | b ca | Male Pill Bug |  | bug
* Kakariko Gorge Female Pill Bug | b cb | Female Pill Bug |  | bug
* Kakariko Gorge Poe | p 38 3A | Poe Soul | Shadow_Crystal | poe

@ Eldin Lantern Cave
> Kakariko Gorge | smash
* Eldin Lantern Cave First Chest | c 20 3d | Red Rupee | webs
* Eldin Lantern Cave Lantern Chest | c 20 3e | Piece of Heart | Lantern
* Eldin Lantern Cave Second Chest | c 20 3f | Purple Rupee | webs
* Eldin Lantern Cave Poe | p 20 60 | Poe Soul | Shadow_Crystal and webs | poe

@ Kakariko Gorge Keese Grotto
> Kakariko Gorge

@ Eldin Field
> Eldin Field Near Castle Town | Been_to_Eldin_Field_Near_Castle_Town and Been_to_Kakariko_Malo_Mart
> Eldin Field Lava Cave Ledge | Clawshot
> Kakariko Gorge | smash
> Kakariko Elde Inn
> North Eldin Field | smash
> Eldin Field Bomskit Grotto | Shadow_Crystal
> Eldin Field Water Bomb Fish Grotto | Shadow_Crystal
* Eldin Field Bomb Rock Chest | c 38 2 | Piece of Heart | smash
* Bridge of Eldin Owl Statue Chest | c 38 3 | Piece of Heart | Dominion_Rod(2)
* Bridge of Eldin Owl Statue Sky Character | x Bridge of Eldin Owl Statue Sky Character | Sky Character | Dominion_Rod(2) | sky
* Eldin Field Male Grasshopper | b c6 | Male Grasshopper |  | bug
* Eldin Field Female Grasshopper | b c7 | Female Grasshopper |  | bug
* Bridge of Eldin Male Phasmid | b c8 | Male Phasmid | Clawshot or Boomerang | bug
* Bridge of Eldin Female Phasmid | b c9 | Female Phasmid | Clawshot or Boomerang | bug

@ Eldin Field Near Castle Town
> Eldin Field | Been_to_Kakariko_Malo_Mart
> Outside Castle Town East
! Been to Eldin Field Near Castle Town
* Goron Springwater Rush | g 38 21 | Piece of Heart | Been_to_Lower_Kakariko_Village and Been_to_Kakariko_Malo_Mart

@ Eldin Field Lava Cave Ledge
> Eldin Field
> Eldin Field Lava Cave Lower | Iron_Boots
* Eldin Stockcave Upper Chest | c 22 3f | Red Rupee | Iron_Boots

@ Eldin Field Lava Cave Lower
> Eldin Field | Clawshot
* Eldin Stockcave Lantern Chest | c 22 3d | Orange Rupee | Lantern
* Eldin Stockcave Lowest Chest | c 22 3e | Piece of Heart

@ North Eldin Field
> Eldin Field | smash
> Eldin Field Outside Hidden Village | Been_to_Kakariko_Renados_Sanctuary and Wooden_Statue
> Eldin Field Grotto Platform | Spinner
> Lanayru Field

@ Eldin Field Outside Hidden Village
> North Eldin Field | Been_to_Kakariko_Renados_Sanctuary and Wooden_Statue
> Hidden Village

@ Eldin Field Grotto Platform
> North Eldin Field | Spinner
> Eldin Field Stalfos Grotto | Shadow_Crystal

@ Eldin Field Bomskit Grotto
> Eldin Field
* Eldin Field Bomskit Grotto Left Chest | c 23 a | Purple Rupee | fight
* Eldin Field Bomskit Grotto Lantern Chest | c 23 6 | Purple Rupee | fight and Lantern

@ Eldin Field Water Bomb Fish Grotto
> Eldin Field
! Bombs for Sale | Fishing_Rod
! Water Bombs for Sale | Fishing_Rod
* Eldin Field Water Bomb Fish Grotto Chest | c 27 10 | Purple Rupee

@ Eldin Field Stalfos Grotto
> Eldin Field Grotto Platform
* Eldin Field Stalfos Grotto Right Small Chest | c 24 11 | Bombs (5)
* Eldin Field Stalfos Grotto Left Small Chest | c 24 12 | Bombs (5)
* Eldin Field Stalfos Grotto Stalfos Chest | c 24 2 | Piece of Heart | smash

@ Kakariko Elde Inn
> Kakariko Gorge
> Death Mountain Near Kakariko
> Eldin Field
> Lake Hylia | (Iron_Boots or Zora_Armor) and water_bombs
! Arrows | Fyrus_Beaten
! Bombs for Sale
! Water Bombs for Sale
! Hot Spring Water | bottle
! Been to Kakariko Malo Mart
! Been to Kakariko Renados Sanctuary
! Been to Kakariko Top of Watchtower
! Been to Lower Kakariko Village
* Eldin Spring Underwater Chest | c 2e 15 | Piece of Heart | smash and Iron_Boots
* Kakariko Village Bomb Rock Spire Heart Piece | i 2e 8c | Piece of Heart | bombs and Boomerang
* Kakariko Village Bomb Shop Poe | p 2e 5E | Poe Soul | Shadow_Crystal | poe
* Kakariko Village Watchtower Poe | p 2e 5F | Poe Soul | Shadow_Crystal | poe
* Kakariko Watchtower Alcove Chest | c 2e 14 | Orange Rupee | smash
* Talo Sharpshooting | g 2e 21 | Piece of Heart | Fyrus_Beaten and bow
* Renado's Letter | g 44 80 | Renado's Letter | Armogohma_Beaten
* Ilia Memory Reward | g 2c 84 | Horse Call | Ilias_Charm
* Shad Dominion Rod | g 4b 46 | Dominion Rod | Sky_Character
* Kakariko Village Malo Mart Hylian Shield | x Kakariko Village Malo Mart Hylian Shield | Hylian Shield |  | shop
* Kakariko Village Malo Mart Hawkeye | x Kakariko Village Malo Mart Hawkeye | Hawkeye | Fyrus_Beaten and Been_to_Kakariko_Top_of_Watchtower and bow | shop
* Kakariko Village Malo Mart Wooden Shield | x Kakariko Village Malo Mart Wooden Shield | Wooden Shield |  | shop
* Kakariko Inn Chest | c 44 17 | Red Rupee
* Kakariko Village Female Ant | b d5 | Female Ant |  | bug
* Barnes Bomb Bag | g 44 50 | Bomb Bag
* Kakariko Watchtower Chest | c 44 11 | Purple Rupee
* Kakariko Graveyard Lantern Chest | c 30 18 | Purple Rupee | Lantern
* Gift From Ralis | g 30 3d | Fishing Rod | Asheis_Sketch
* Rutelas Blessing | g 30 31 | Zora Armor
* Kakariko Graveyard Male Ant | b d4 | Male Ant |  | bug
* Kakariko Graveyard Grave Poe | p 30 57 | Poe Soul | Shadow_Crystal | poe
* Kakariko Graveyard Open Poe | p 30 58 | Poe Soul | Shadow_Crystal | poe
* Kakariko Graveyard Golden Wolf | x Kakariko Graveyard Golden Wolf | Hidden Skill | Shadow_Crystal and Been_to_Snowpeak_Climb_Upper | skill

@ South Faron Woods
> Faron Woods Cave | Coros_Key or Shadow_Crystal
> South Faron Woods Owl Statue Area | smash
> Ordon Ranch
> Faron Field | forest_open or Diababa_Beaten
> Faron Woods Coro's House Upper | Shadow_Crystal
* Coro Bottle | g 2d 9d | Bottle of Lantern Oil |  | shop
* Coro Lantern | g 2d 48 | Lantern
* Coro Gate Key | g 2d fe | Coro's Key

@ Faron Woods Cave
> South Faron Woods | Shadow_Crystal or Coros_Key
> Mist Area Inside Mist | Lantern
> Mist Area Under Owl Statue Chest | Lantern or Shadow_Crystal
* South Faron Cave Chest | c 28 1f | Yellow Rupee

@ Faron Woods Coro's House Upper
> South Faron Woods

@ South Faron Woods Owl Statue Area
> South Faron Woods | smash
> Mist Area Near Owl Statue Chest | (forest_open or Diababa_Beaten) and Dominion_Rod(2) and Shadow_Crystal
* Faron Woods Owl Statue Sky Character | x Faron Woods Owl Statue Sky Character | Sky Character | (forest_open or Diababa_Beaten) and Dominion_Rod(2) | sky

@ Mist Area Near Owl Statue Chest
> South Faron Woods Owl Statue Area
> Mist Area Under Owl Statue Chest
* Faron Woods Owl Statue Chest | c 2d 1e | Piece of Heart

@ Mist Area Inside Mist
> Faron Woods Cave | Lantern
> Mist Area Under Owl Statue Chest | Lantern
> Mist Area Faron Mist Cave | Lantern
> Mist Area Near North Faron Woods | Lantern
* Faron Mist Stump Chest | c 2d 1c | Red Rupee | Lantern
* Faron Mist North Chest | c 2d 1b | Yellow Rupee | Lantern
* Faron Mist South Chest | c 2d 1d | Purple Rupee | Lantern

@ Mist Area Under Owl Statue Chest
> Mist Area Inside Mist | Lantern
> Mist Area Center Stump | Shadow_Crystal

@ Mist Area Center Stump
> Mist Area Inside Mist | Lantern
> Mist Area Near North Faron Woods | Shadow_Crystal
* Faron Mist Poe | p 2d 5D | Poe Soul | Shadow_Crystal | poe

@ Mist Area Faron Mist Cave
> Mist Area Inside Mist | Lantern
* Faron Mist Cave Open Chest | c 2d 18 | North Faron Gate Key
* Faron Mist Cave Lantern Chest | c 2d 1a | Piece of Heart | Lantern

@ Mist Area Near North Faron Woods
> Mist Area Inside Mist | Lantern
> Faron Woods Cave | Shadow_Crystal
> North Faron Woods | North_Faron_Gate_Key

@ North Faron Woods
> Mist Area Near North Faron Woods | North_Faron_Gate_Key
> North Faron Lost Woods Entrance | Shadow_Crystal
> Forest Temple Entrance
* North Faron Woods Deku Baba Chest | c 2d 3f | Yellow Rupee
* Faron Woods Golden Wolf | x Faron Woods Golden Wolf | Hidden Skill |  | skill

@ North Faron Lost Woods Entrance
> Lost Woods
! Been to North Faron Lost Woods Entrance

@ Faron Field
> Outside Castle Town South | Hot_Spring_Water and Been_to_Outside_Castle_Town_South
> South Faron Woods
> Kakariko Gorge
> Lanayru Field
> Faron Field Corner Grotto | Shadow_Crystal
> Faron Field Fishing Grotto | Shadow_Crystal
! Been to Faron Field
* Faron Field Bridge Chest | c 38 6 | Orange Rupee | Clawshot
* Faron Field Tree Heart Piece | i 38 81 | Piece of Heart | Boomerang or Clawshot
* Faron Field Male Beetle | b c0 | Male Beetle |  | bug
* Faron Field Female Beetle | b c1 | Female Beetle | Boomerang or Clawshot | bug
* Faron Field Poe | p 38 39 | Poe Soul | Shadow_Crystal | poe

@ Faron Field Corner Grotto
> Faron Field
* Faron Field Corner Grotto Right Chest | c 24 c | Red Rupee
* Faron Field Corner Grotto Left Chest | c 24 b | Red Rupee
* Faron Field Corner Grotto Rear Chest | c 24 d | Yellow Rupee

@ Faron Field Fishing Grotto
> Faron Field

@ Lost Woods
> Lost Woods Lower Battle Arena | bow and Shadow_Crystal
> Lost Woods Upper Battle Arena | bow and Shadow_Crystal
> North Faron Lost Woods Entrance
! Arrows
* Lost Woods Lantern Chest | c 36 3 | Bombs (30) | Lantern and bow
* Lost Woods Waterfall Poe | p 36 11 | Poe Soul | Shadow_Crystal | poe

@ Lost Woods Lower Battle Arena
> Lost Woods
> Sacred Grove Lower | bow
> Lost Woods Baba Serpent Grotto | smash and Shadow_Crystal
* Sacred Grove Spinner Chest | c 36 2 | Orange Rupee | Spinner
* Lost Woods Boulder Poe | p 36 10 | Poe Soul | Shadow_Crystal and smash | poe

@ Lost Woods Upper Battle Arena
> Sacred Grove Before Block | bow

@ Lost Woods Baba Serpent Grotto
> Lost Woods Lower Battle Arena
* Sacred Grove Baba Serpent Grotto Chest | c 24 3 | Piece of Heart | fight and pull_down

@ Sacred Grove Before Block
> Lost Woods Upper Battle Arena
> Sacred Grove Upper
! Been to Sacred Grove Before Block

@ Sacred Grove Upper
> Sacred Grove Lower
> Sacred Grove Past | Sword(3)

@ Sacred Grove Lower
> Lost Woods Lower Battle Arena
> Sacred Grove Upper | Been_to_Sacred_Grove_Before_Block
* Sacred Grove Male Snail | b d0 | Male Snail | Clawshot or Boomerang | bug
* Sacred Grove Master Sword Poe | p 36 0F | Poe Soul | Shadow_Crystal | poe
* Sacred Grove Pedestal Master Sword | g 36 29 | Sword
* Sacred Grove Pedestal Shadow Crystal | x Sacred Grove Pedestal Shadow Crystal | Shadow Crystal

@ Sacred Grove Past
> Sacred Grove Past Behind Window | Sword(3)
> Sacred Grove Upper
* Sacred Grove Past Owl Statue Chest | c 36 1 | Piece of Heart | Dominion_Rod
* Sacred Grove Female Snail | b d1 | Female Snail | Clawshot or Boomerang | bug
* Sacred Grove Temple of Time Owl Statue Poe | p 36 1E | Poe Soul | Shadow_Crystal and Dominion_Rod | poe

@ Sacred Grove Past Behind Window
> Sacred Grove Past
> Temple of Time Entrance

@ Gerudo Desert Cave of Ordeals Floors 01-11
> Gerudo Desert Cave of Ordeals Plateau | Clawshot
> Gerudo Desert Cave of Ordeals Floors 12-21 | Spinner and (hit or Slingshot) and (Boomerang or bow) and fight and hurt

@ Gerudo Desert Cave of Ordeals Floors 12-21
> Gerudo Desert Cave of Ordeals Floors 22-31 | fight and Ball_and_Chain and hit and (bombs or Clawshot) and Shadow_Crystal
* Cave of Ordeals Floor 17 Poe | p 1f 45 | Poe Soul | Spinner and Shadow_Crystal and fight and hit and (bombs or Clawshot) | poe

@ Gerudo Desert Cave of Ordeals Floors 22-31
> Gerudo Desert Cave of Ordeals Floors 32-41 | Dominion_Rod(2) and Shadow_Crystal and fight and hurt and smash and hit

@ Gerudo Desert Cave of Ordeals Floors 32-41
> Gerudo Desert Cave of Ordeals Floors 42-50 | Clawshot(2) and hurt and fight and hit and Shadow_Crystal and Ball_and_Chain and Sword
* Cave of Ordeals Floor 33 Poe | p 1f 46 | Poe Soul | Shadow_Crystal and Dominion_Rod(2) and (Ball_and_Chain or bow or bombs) and fight and hit and hurt | poe

@ Gerudo Desert Cave of Ordeals Floors 42-50
* Cave of Ordeals Floor 44 Poe | p 1f 47 | Poe Soul | Shadow_Crystal and Clawshot(2) and fight and hurt and strong and (bow or Ball_and_Chain) | poe

@ Gerudo Desert
> Gerudo Desert Cave of Ordeals Plateau | Clawshot and (Shadow_Crystal or Sword)
> Gerudo Desert Basin
> Gerudo Desert Skulltula Grotto | Shadow_Crystal
* Gerudo Desert Peahat Ledge Chest | c 3b b | Red Rupee | Clawshot
* Gerudo Desert East Canyon Chest | c 3b 6 | Red Rupee
* Gerudo Desert Lone Small Chest | c 3b 5 | Arrows (10)
* Gerudo Desert West Canyon Chest | c 3b 7 | Purple Rupee | Clawshot
* Gerudo Desert South Chest Behind Wooden Gates | c 3b 0 | Orange Rupee | fight
* Gerudo Desert Owl Statue Chest | c 3b 1 | Orange Rupee | Dominion_Rod(2)
* Gerudo Desert Owl Statue Sky Character | x Gerudo Desert Owl Statue Sky Character | Sky Character | Dominion_Rod(2) | sky
* Gerudo Desert Male Dayfly | b d6 | Male Dayfly |  | bug
* Gerudo Desert Female Dayfly | b d7 | Female Dayfly |  | bug
* Gerudo Desert East Poe | p 3b 5C | Poe Soul | Shadow_Crystal | poe

@ Gerudo Desert Cave of Ordeals Plateau
> Gerudo Desert
> Gerudo Desert Cave of Ordeals Floors 01-11
* Gerudo Desert Poe Above Cave of Ordeals | p 3b 5D | Poe Soul | Shadow_Crystal | poe

@ Gerudo Desert Basin
> Gerudo Desert | fight
> Gerudo Desert North East Ledge | Clawshot
> Bulblin Camp | fight
> Gerudo Desert Chu Grotto | Shadow_Crystal
! Been to Gerudo Desert Basin
* Gerudo Desert Northeast Chest Behind Gates | c 3b 2 | Red Rupee | fight
* Gerudo Desert Campfire North Chest | c 3b 8 | Red Rupee
* Gerudo Desert Campfire East Chest | c 3b 9 | Purple Rupee | fight
* Gerudo Desert Campfire West Chest | c 3b a | Arrows (10) | fight
* Gerudo Desert Northwest Chest Behind Gates | c 3b 3 | Red Rupee | fight

@ Gerudo Desert North East Ledge
> Gerudo Desert Basin
> Gerudo Desert Rock Grotto | Shadow_Crystal
* Gerudo Desert North Peahat Poe | p 3b 5B | Poe Soul | Shadow_Crystal | poe

@ Bulblin Camp
> Gerudo Desert Basin | Been_to_Gerudo_Desert_Basin and fight
> Outside Arbiter's Grounds | Bulblin_Camp_Key and big_bulblin
* Gerudo Desert North Small Chest Before Bulblin Camp | c 3b d | Arrows (10)
* Outside Bulblin Camp Poe | p 3b 33 | Poe Soul | Shadow_Crystal | poe
* Gerudo Desert Golden Wolf | x Gerudo Desert Golden Wolf | Hidden Skill | Shadow_Crystal and Been_to_Lake_Hylia | skill
* Bulblin Camp First Chest Under Tower At Entrance | c 37 3f e0 | Arrows (20)
* Bulblin Camp Small Chest in Back of Camp | c 37 3f 60 | Purple Rupee
* Bulblin Camp Roasted Boar | g 37 21 | Piece of Heart | fight or Iron_Boots
* Bulblin Camp Poe | p 37 78 | Poe Soul | Shadow_Crystal and Bulblin_Camp_Key and big_bulblin | poe
* Bulblin Guard Key | g 37 20 | Bulblin Camp Key | fight

@ Gerudo Desert Skulltula Grotto
> Gerudo Desert
* Gerudo Desert Skulltula Grotto Chest | c 26 8 | Orange Rupee | fight

@ Gerudo Desert Chu Grotto
> Gerudo Desert Basin

@ Gerudo Desert Rock Grotto
> Gerudo Desert North East Ledge
* Gerudo Desert Rock Grotto Lantern Chest | c 25 e | Orange Rupee | smash and Lantern
* Gerudo Desert Rock Grotto First Poe | p 25 0F | Poe Soul | Shadow_Crystal and smash | poe
* Gerudo Desert Rock Grotto Second Poe | p 25 10 | Poe Soul | Shadow_Crystal and smash | poe

@ Outside Arbiter's Grounds
> Bulblin Camp
> Arbiter's Grounds Entrance
* Outside Arbiter's Grounds Lantern Chest | c 37 f | Purple Rupee | Lantern
* Outside Arbiter's Grounds Poe | p 37 5A | Poe Soul | Shadow_Crystal | poe

@ Mirror Chamber Lower
> Arbiter's Grounds Boss Room | Been_to_Arbiters_Grounds_Boss_Room and Spinner and Sword
> Mirror Chamber Upper

@ Mirror Chamber Upper
> Mirror Chamber Lower | Shadow_Crystal or Sword
> Mirror Chamber Portal | (Shadow_Crystal or Sword) and (palace_open or (palace_shards and Mirror_Shard(4)))
! Mirror Chamber Portal | Shadow_Crystal or Sword

@ Mirror Chamber Portal
> Mirror Chamber Upper | Shadow_Crystal or Sword
> Palace of Twilight East Wing

@ Castle Town East
> Lanayru Field
> Castle Town North Inside Barrier | castle_open or (castle_palace and Zant_Beaten) or (castle_rewards and Fused_Shadow(3) and Mirror_Shard(4))
> Outside Castle Town East
> Castle Town Doctor's Office Lower | Invoice
> Castle Town Jovani's House | Shadow_Crystal
> Outside Castle Town South
! Arrows
! Been to Castle Town South
* Charlo Donation Blessing | g 35 21 | Piece of Heart
* STAR Prize 1 | g 4a 55 | Bow | Clawshot
* STAR Prize 2 | g 4a 56 | Bow | Clawshot(2)
* Castle Town Goron Shop Hylian Shield | x Castle Town Goron Shop Hylian Shield | Hylian Shield |  | shop
* Castle Town Malo Mart Magic Armor | x Castle Town Malo Mart Magic Armor | Magic Armor | Been_to_Kakariko_Malo_Mart and Been_to_Lower_Kakariko_Village and Wallet | shop
* North Castle Town Golden Wolf | x North Castle Town Golden Wolf | Hidden Skill | Shadow_Crystal and Been_to_Hidden_Village | skill
* Agitha Female Ant Reward | x Agitha Female Ant Reward | Purple Rupee | Female_Ant | agitha
* Agitha Female Beetle Reward | x Agitha Female Beetle Reward | Purple Rupee | Female_Beetle | agitha
* Agitha Female Butterfly Reward | x Agitha Female Butterfly Reward | Purple Rupee | Female_Butterfly | agitha
* Agitha Female Dayfly Reward | x Agitha Female Dayfly Reward | Orange Rupee | Female_Dayfly | agitha
* Agitha Female Dragonfly Reward | x Agitha Female Dragonfly Reward | Orange Rupee | Female_Dragonfly | agitha
* Agitha Female Grasshopper Reward | x Agitha Female Grasshopper Reward | Orange Rupee | Female_Grasshopper | agitha
* Agitha Female Ladybug Reward | x Agitha Female Ladybug Reward | Orange Rupee | Female_Ladybug | agitha
* Agitha Female Mantis Reward | x Agitha Female Mantis Reward | Orange Rupee | Female_Mantis | agitha
* Agitha Female Phasmid Reward | x Agitha Female Phasmid Reward | Orange Rupee | Female_Phasmid | agitha
* Agitha Female Pill Bug Reward | x Agitha Female Pill Bug Reward | Purple Rupee | Female_Pill_Bug | agitha
* Agitha Female Snail Reward | x Agitha Female Snail Reward | Purple Rupee | Female_Snail | agitha
* Agitha Female Stag Beetle Reward | x Agitha Female Stag Beetle Reward | Orange Rupee | Female_Stag_Beetle | agitha
* Agitha Male Ant Reward | x Agitha Male Ant Reward | Orange Rupee | Male_Ant | agitha
* Agitha Male Beetle Reward | x Agitha Male Beetle Reward | Orange Rupee | Male_Beetle | agitha
* Agitha Male Butterfly Reward | x Agitha Male Butterfly Reward | Orange Rupee | Male_Butterfly | agitha
* Agitha Male Dayfly Reward | x Agitha Male Dayfly Reward | Purple Rupee | Male_Dayfly | agitha
* Agitha Male Dragonfly Reward | x Agitha Male Dragonfly Reward | Purple Rupee | Male_Dragonfly | agitha
* Agitha Male Grasshopper Reward | x Agitha Male Grasshopper Reward | Wallet | Male_Grasshopper | agitha
* Agitha Male Ladybug Reward | x Agitha Male Ladybug Reward | Purple Rupee | Male_Ladybug | agitha
* Agitha Male Mantis Reward | x Agitha Male Mantis Reward | Purple Rupee | Male_Mantis | agitha
* Agitha Male Phasmid Reward | x Agitha Male Phasmid Reward | Wallet | Male_Phasmid | agitha
* Agitha Male Pill Bug Reward | x Agitha Male Pill Bug Reward | Orange Rupee | Male_Pill_Bug | agitha
* Agitha Male Snail Reward | x Agitha Male Snail Reward | Purple Rupee | Male_Snail | agitha
* Agitha Male Stag Beetle Reward | x Agitha Male Stag Beetle Reward | Purple Rupee | Male_Stag_Beetle | agitha
* Telma Invoice | g 46 81 | Invoice | Renados_Letter

@ Castle Town North Inside Barrier
> Castle Town East
> Hyrule Castle Entrance

@ Castle Town Doctor's Office Upper
> Castle Town East
> Castle Town Doctor's Office Lower
* Doctor's Office Balcony Chest | c 35 1 | Red Rupee

@ Castle Town Doctor's Office Lower
> Castle Town East | Invoice
> Castle Town Doctor's Office Upper | Shadow_Crystal
! Been to Castle Town Doctors Office Lower

@ Castle Town Jovani's House
> Castle Town East
* Jovani House Poe | p 49 7C | Poe Soul | Shadow_Crystal | poe
* Jovani 20 Poe Soul Reward | g 49 75 | Bottle of Fairy Tears | Poe_Soul(20)
* Jovani 60 Poe Soul Reward | g 49 7 | Silver Rupee | Poe_Soul(60)

@ Lanayru Field
> Lanayru Field Cave Entrance | smash
> Lanayru Field Behind Boulder | smash
> Hyrule Field Near Spinner Rails | smash
> North Eldin Field
> Lanayru Field Chu Grotto | Shadow_Crystal
> Lanayru Field Skulltula Grotto | Shadow_Crystal
> Lanayru Field Poe Grotto | Shadow_Crystal
> Outside Castle Town West Grotto Ledge | Clawshot
> Castle Town East
> Lake Hylia Bridge Grotto Ledge | launch and Clawshot
> Faron Field
> Lake Hylia
> Lake Hylia Shell Blade Grotto | Shadow_Crystal
* Lanayru Field Behind Gate Underwater Chest | c 38 7 | Orange Rupee | Iron_Boots
* Lanayru Field Male Stag Beetle | b c4 | Male Stag Beetle | Clawshot or Boomerang | bug
* Lanayru Field Female Stag Beetle | b c5 | Female Stag Beetle | Clawshot or Boomerang | bug
* Lanayru Field Bridge Poe | p 38 33 | Poe Soul | Shadow_Crystal | poe
* Hyrule Field Amphitheater Owl Statue Chest | c 39 b | Orange Rupee | Dominion_Rod(2)
* Hyrule Field Amphitheater Owl Statue Sky Character | x Hyrule Field Amphitheater Owl Statue Sky Character | Sky Character | Dominion_Rod(2) | sky
* West Hyrule Field Male Butterfly | b c2 | Male Butterfly |  | bug
* West Hyrule Field Female Butterfly | b c3 | Female Butterfly | Clawshot or Boomerang or Been_to_Outside_Castle_Town_West_Grotto_Ledge | bug
* Hyrule Field Amphitheater Poe | p 39 49 | Poe Soul | Shadow_Crystal | poe
* West Hyrule Field Golden Wolf | x West Hyrule Field Golden Wolf | Hidden Skill | Shadow_Crystal and Been_to_Upper_Zoras_River | skill
* Lake Hylia Bridge Vines Chest | c 38 a | Orange Rupee | Clawshot
* Lake Hylia Bridge Owl Statue Chest | c 38 f | Orange Rupee | Dominion_Rod(2) and Clawshot
* Lake Hylia Bridge Owl Statue Sky Character | x Lake Hylia Bridge Owl Statue Sky Character | Sky Character | Dominion_Rod(2) and Clawshot | sky
* Lake Hylia Bridge Male Mantis | b cc | Male Mantis | Clawshot or Boomerang | bug
* Lake Hylia Bridge Female Mantis | b cd | Female Mantis | Clawshot or Boomerang | bug
* Outside Lanayru Spring Left Statue Chest | c 34 1 | Purple Rupee
* Outside Lanayru Spring Right Statue Chest | c 34 6 | Orange Rupee
* Flight By Fowl Top Platform Reward | e 34 106 | Orange Rupee
* Flight By Fowl Second Platform Chest | c 34 0 | Piece of Heart
* Flight By Fowl Third Platform Chest | c 34 2 | Purple Rupee
* Flight By Fowl Fourth Platform Chest | c 34 8 | Red Rupee
* Flight By Fowl Fifth Platform Chest | c 34 7 | Yellow Rupee
* Flight By Fowl Ledge Poe | p 34 4D | Poe Soul | Shadow_Crystal | poe
* Isle of Riches Poe | p 34 47 | Poe Soul | Shadow_Crystal | poe

@ Lanayru Field Cave Entrance
> Lanayru Field | smash
> Lanayru Ice Puzzle Cave

@ Lanayru Field Behind Boulder
> Lanayru Field | smash
> Zora's Domain West Ledge

@ Hyrule Field Near Spinner Rails
> Lanayru Field | smash
* Lanayru Field Spinner Track Chest | c 38 8 | Piece of Heart | Spinner

@ Lanayru Ice Puzzle Cave
> Lanayru Field Cave Entrance
* Lanayru Ice Block Puzzle Cave Chest | c 1e 0 | Piece of Heart | Ball_and_Chain

@ Lanayru Field Chu Grotto
> Lanayru Field

@ Lanayru Field Skulltula Grotto
> Lanayru Field
* Lanayru Field Skulltula Grotto Chest | c 26 13 | Orange Rupee | fight and Lantern and (Shadow_Crystal or Sword or smash)

@ Lanayru Field Poe Grotto
> Lanayru Field
* Lanayru Field Poe Grotto Left Poe | p 23 0B | Poe Soul | Shadow_Crystal | poe
* Lanayru Field Poe Grotto Right Poe | p 23 0A | Poe Soul | Shadow_Crystal | poe

@ Outside Castle Town West Grotto Ledge
> Lanayru Field
> Outside Castle Town West Helmasaur Grotto | Shadow_Crystal
! Been to Outside Castle Town West Grotto Ledge

@ Outside Castle Town West Helmasaur Grotto
> Outside Castle Town West Grotto Ledge
* West Hyrule Field Helmasaur Grotto Chest | c 23 0 | Orange Rupee | fight

@ Outside Castle Town East
> Eldin Field Near Castle Town
> Castle Town East
* East Castle Town Bridge Poe | p 39 47 | Poe Soul | Shadow_Crystal | poe

@ Outside Castle Town South
> Castle Town East
> Faron Field | Hot_Spring_Water
> Lake Hylia
> Outside Castle Town South Tektite Grotto | Shadow_Crystal
! Been to Outside Castle Town South
* Outside South Castle Town Tightrope Chest | c 39 c | Orange Rupee | Clawshot and Shadow_Crystal
* Outside South Castle Town Fountain Chest | c 39 e | Orange Rupee | Spinner and Clawshot
* Outside South Castle Town Double Clawshot Chasm Chest | c 39 d | Orange Rupee | Clawshot(2)
* Wooden Statue | g 39 82 | Wooden Statue | Been_to_Castle_Town_Doctors_Office_Lower and Shadow_Crystal and Been_to_Castle_Town_South
* Outside South Castle Town Male Ladybug | b ce | Male Ladybug |  | bug
* Outside South Castle Town Female Ladybug | b cf | Female Ladybug |  | bug
* Outside South Castle Town Poe | p 39 30 | Poe Soul | Shadow_Crystal | poe
* Outside South Castle Town Golden Wolf | x Outside South Castle Town Golden Wolf | Hidden Skill | Shadow_Crystal and Been_to_North_Faron_Lost_Woods_Entrance | skill

@ Outside Castle Town South Tektite Grotto
> Outside Castle Town South
* Outside South Castle Town Tektite Grotto Chest | c 27 1 | Orange Rupee | fight

@ Lake Hylia Bridge Grotto Ledge
> Lanayru Field
> Lake Hylia Bridge Bubble Grotto | Shadow_Crystal
* Lake Hylia Bridge Cliff Chest | c 38 9 | Purple Rupee
* Lake Hylia Bridge Cliff Poe | p 38 3B | Poe Soul | Shadow_Crystal | poe

@ Lake Hylia Bridge Bubble Grotto
> Lake Hylia Bridge Grotto Ledge
* Lake Hylia Bridge Bubble Grotto Chest | c 26 4 | Orange Rupee | hit

@ Lake Hylia
> Lake Hylia Cave Entrance | smash
> Lake Hylia Lakebed Temple Entrance | Zora_Armor and Iron_Boots and water_bombs
> Lanayru Field
> Gerudo Desert | Aurus_Memo
> Fishing Hole | Shadow_Crystal
> Lake Hylia Water Toadpoli Grotto | Shadow_Crystal
> City in the Sky Entrance | Sky_Character(7) and Clawshot
! Been to Lake Hylia
* Lake Hylia Underwater Chest | c 34 5 | Orange Rupee | Iron_Boots
* Auru Gift To Fyer | g 34 90 | Auru's Memo
* Lake Hylia Alcove Poe | p 34 46 | Poe Soul | Shadow_Crystal | poe
* Lake Hylia Dock Poe | p 34 4B | Poe Soul | Shadow_Crystal | poe
* Lake Hylia Tower Poe | p 34 4C | Poe Soul | Shadow_Crystal | poe
* Plumm Fruit Balloon Minigame | g 3d 21 | Piece of Heart | Shadow_Crystal
* Lanayru Spring Underwater Left Chest | c 34 c | Blue Rupee | Iron_Boots
* Lanayru Spring Underwater Right Chest | c 34 a | Yellow Rupee | Iron_Boots
* Lanayru Spring Back Room Left Chest | c 34 1c | Bombs (5) | Clawshot
* Lanayru Spring Back Room Right Chest | c 34 1b | Blue Rupee | Clawshot
* Lanayru Spring Back Room Lantern Chest | c 34 1d | Piece of Heart | Clawshot and Lantern
* Lanayru Spring East Double Clawshot Chest | c 34 4 | Orange Rupee | Clawshot(2)
* Lanayru Spring West Double Clawshot Chest | c 34 3 | Orange Rupee | Clawshot(2)

@ Lake Hylia Cave Entrance
> Lake Hylia | smash
> Lake Hylia Long Cave

@ Lake Hylia Lakebed Temple Entrance
> Lake Hylia | Zora_Armor and Iron_Boots and water_bombs
> Lakebed Temple Entrance

@ Lake Hylia Long Cave
> Lake Hylia Cave Entrance
* Lake Lantern Cave First Chest | c 21 1 | Bomblings (5) | smash and Lantern
* Lake Lantern Cave Second Chest | c 21 2 | Yellow Rupee | smash and Lantern
* Lake Lantern Cave Third Chest | c 21 6 | Red Rupee | smash and Lantern
* Lake Lantern Cave Fourth Chest | c 21 0 | Arrows (10) | smash and Lantern
* Lake Lantern Cave Fifth Chest | c 21 7 | Red Rupee | smash and Lantern
* Lake Lantern Cave Sixth Chest | c 21 e | Orange Rupee | smash and Lantern
* Lake Lantern Cave Seventh Chest | c 21 8 | Red Rupee | smash and Lantern
* Lake Lantern Cave Eighth Chest | c 21 a | Bomblings (5) | smash and Lantern
* Lake Lantern Cave Ninth Chest | c 21 9 | Arrows (10) | smash and Lantern
* Lake Lantern Cave Tenth Chest | c 21 5 | Purple Rupee | smash and Lantern
* Lake Lantern Cave Eleventh Chest | c 21 b | Bomblings (10) | smash and Lantern
* Lake Lantern Cave Twelfth Chest | c 21 4 | Purple Rupee | smash and Lantern
* Lake Lantern Cave Thirteenth Chest | c 21 c | Seeds (50) | smash and Lantern
* Lake Lantern Cave Fourteenth Chest | c 21 d | Orange Rupee | smash and Lantern
* Lake Lantern Cave End Lantern Chest | c 21 3 | Piece of Heart | smash and Lantern
* Lake Lantern Cave First Poe | p 21 5E | Poe Soul | Shadow_Crystal and smash and Lantern | poe
* Lake Lantern Cave Second Poe | p 21 5D | Poe Soul | Shadow_Crystal and smash and Lantern | poe
* Lake Lantern Cave Final Poe | p 21 5F | Poe Soul | Shadow_Crystal and smash and Lantern | poe

@ Lake Hylia Shell Blade Grotto
> Lanayru Field
* Lake Hylia Shell Blade Grotto Chest | c 27 15 | Orange Rupee | water_bombs or (Sword and Iron_Boots)

@ Lake Hylia Water Toadpoli Grotto
> Lake Hylia
* Lake Hylia Water Toadpoli Grotto Chest | c 27 5 | Orange Rupee | Sword or Ball_and_Chain or bow

@ Fishing Hole
> Lanayru Field
> Upper Zora's River Iza's House | Sword or Upper_Zoras_River_Portal
> Fishing Hole Piece of Heart
> Zora's Domain West Ledge | Clawshot or Shadow_Crystal or smash
> Snowpeak Climb Lower
! Been to Upper Zoras River
! Been to Zoras Domain
! Been to Zoras Domain Throne Room
* Upper Zora's River Female Dragonfly | b d3 | Female Dragonfly |  | bug
* Upper Zora's River Poe | p 3d 48 | Poe Soul | Shadow_Crystal | poe
! Upper Zoras River Portal | Shadow_Crystal or Sword
* Fishing Hole Bottle | g 3e 60 | Bottle | Fishing_Rod
* Zora's Domain Chest By Mother and Child Isles | c 32 1e | Yellow Rupee
* Zora's Domain Chest Behind Waterfall | c 32 1a | Red Rupee | Shadow_Crystal
* Zora's Domain Male Dragonfly | b d2 | Male Dragonfly |  | bug
* Zora's Domain Mother and Child Isle Poe | p 32 4A | Poe Soul | Shadow_Crystal | poe
* Zora's Domain Waterfall Poe | p 32 49 | Poe Soul | Shadow_Crystal | poe
* Zora's Domain Light All Torches Chest | c 32 13 | Purple Rupee | Lantern and Iron_Boots
* Zora's Domain Extinguish All Torches Chest | c 32 14 | Purple Rupee | Boomerang and Iron_Boots
* Zora's Domain Underwater Goron | g 32 51 | Bomb Bag | water_bombs and Iron_Boots and Zora_Armor

@ Upper Zora's River Iza's House
> Fishing Hole
> Lake Hylia | bow
* Iza Helping Hand | g 34 51 | Bomb Bag | Been_to_Upper_Zoras_River and Sword and bow
* Iza Raging Rapids Minigame | g 34 4f | Giant Bomb Bag | Been_to_Upper_Zoras_River and Sword and bow

@ Fishing Hole Piece of Heart
* Fishing Hole Heart Piece | i 3e 80 | Piece of Heart

@ Zora's Domain West Ledge
> Fishing Hole
> Lanayru Field Behind Boulder

@ Ordon Ranch
> Ordon Shield House Lower
> Ordon Sword House
> Ordon Ranch Grotto | Shadow_Crystal
> South Faron Woods
! Been to Ordon Village
! Been to Outside Links House
* Wooden Sword Chest | c 41 4 | Sword
* Link's Basement Chest | c 41 1 | Purple Rupee | Lantern
* Uli Cradle Delivery | g 2b 4a | Fishing Rod
* Ordon Cat Rescue | g 41 65 | Bottle of Milk | Been_to_Ordon_Village and Fishing_Rod
* Sera Shop Slingshot | g 41 4b | Slingshot |  | shop
* Wrestling With Bo | c 41 2 | Iron Boots
* Herding Goats Reward | g 29 21 | Piece of Heart
* Ordon Spring Golden Wolf | x Ordon Spring Golden Wolf | Hidden Skill | Shadow_Crystal and Been_to_Death_Mountain_Trail | skill

@ Ordon Shield House Lower
> Ordon Ranch
> Ordon Shield House Upper | Shadow_Crystal

@ Ordon Shield House Upper
> Ordon Shield House Lower
> Ordon Ranch | Shadow_Crystal
* Ordon Shield | g 41 2a | Ordon Shield | Shadow_Crystal

@ Ordon Sword House
> Ordon Ranch
* Ordon Sword | g 41 28 | Sword

@ Ordon Ranch Grotto
> Ordon Ranch
* Ordon Ranch Grotto Lantern Chest | c 23 7 | Purple Rupee | Lantern

@ Snowpeak Climb Lower
> Snowpeak Climb Upper | Been_to_Zoras_Domain and Fishing_Rod(2) and Shadow_Crystal
> Fishing Hole
* Ashei Sketch | g 33 91 | Ashei's Sketch

@ Snowpeak Climb Upper
> Snowpeak Climb Lower
> Snowpeak Summit Upper | Shadow_Crystal
> Snowpeak Ice Keese Grotto | Shadow_Crystal
> Snowpeak Freezard Grotto | Shadow_Crystal
! Been to Snowpeak Climb Upper
* Snowpeak Above Freezard Grotto Poe | p 33 7C | Poe Soul | Shadow_Crystal | poe
* Snowpeak Blizzard Poe | p 33 7D | Poe Soul | Shadow_Crystal | poe
* Snowpeak Poe Among Trees | p 33 7B | Poe Soul | Shadow_Crystal | poe

@ Snowpeak Ice Keese Grotto
> Snowpeak Climb Upper

@ Snowpeak Freezard Grotto
> Snowpeak Climb Upper
* Snowpeak Freezard Grotto Chest | c 26 f | Orange Rupee | Ball_and_Chain

@ Snowpeak Summit Upper
> Snowpeak Summit Lower | Snowpeak_Portal or Shadow_Crystal or Sword
> Snowpeak Climb Upper | Shadow_Crystal
* Snowpeak Cave Ice Lantern Chest | c 33 0 | Orange Rupee | Lantern and Ball_and_Chain
* Snowboard Racing Prize | g 33 21 | Piece of Heart | Blizzeta_Beaten and (Snowpeak_Portal or Shadow_Crystal or Sword)
* Snowpeak Cave Ice Poe | p 33 7F | Poe Soul | Shadow_Crystal and Ball_and_Chain | poe
! Snowpeak Portal | Shadow_Crystal or Sword

@ Snowpeak Summit Lower
> Snowpeak Ruins Yeto and Yeta
* Snowpeak Icy Summit Poe | p 33 7E | Poe Soul | Shadow_Crystal | poe
"""
