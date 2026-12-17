"""The Wind Waker: its places, and what it takes to get to them (rules.py).

Which places there are, and what it takes, was worked out by the Wind Waker Randomizer (MIT,
Copyright (c) 2018 LagoLunatic; see THIRD-PARTY.md)."""

# the game's stages with chests in them, as they're numbered below
STAGES = ("LinkUG", "Omasao", "Cave09", "Cave10", "Pnezumi", "Ocmera", "Orichh", "Asoko", "TF_06", "M_NewD2",
          "kindan", "kinMB", "Siren", "SirenMB", "ma2room", "ma3room", "majroom", "MiniKaz", "MiniHyo",
          "ITest62", "Abship", "M_Dai", "M_DaiMB", "kaze", "kazeMB", "GanonJ", "PShip", "PShip2", "PShip3",
          "TF_04", "SubD42", "SubD43", "SubD71", "TF_01", "ShipD", "TF_02", "TF_03", "TyuTyu", "Cave07",
          "WarpD", "Cave01", "Cave04", "ITest63", "Cave03", "Cave05", "Cave02")

TEXT = """
= all_8_triforce_shards | Triforce_Shard_1 and Triforce_Shard_2 and Triforce_Shard_3 and Triforce_Shard_4 and Triforce_Shard_5 and Triforce_Shard_6 and Triforce_Shard_7 and Triforce_Shard_8
= can_get_past_hyrule_barrier | all_8_triforce_shards and Sword(4)
= can_fly_with_deku_leaf_indoors | Deku_Leaf and Magic_Meter
= can_access_ganons_tower | can_get_past_hyrule_barrier and (Hookshot or can_fly_with_deku_leaf_indoors)
= can_complete_memory_dragon_roost_cavern_and_gohma | Grappling_Hook and can_fly_with_deku_leaf_indoors
= can_complete_memory_forbidden_woods_and_kalle_demos | Deku_Leaf and can_fly_with_deku_leaf_indoors and Boomerang
= light_arrows | Bow(3) and Magic_Meter
= can_defeat_jalhalla_poes | Sword or Bow or Bombs or Skull_Hammer
= can_defeat_jalhalla | (Shield(2) or light_arrows) and Power_Bracelets and can_defeat_jalhalla_poes
= can_defeat_molgera | Hookshot and (Sword or Bow or Boomerang or Grappling_Hook or Skull_Hammer or Bombs)
= can_complete_memory_wind_temple_and_molgera | can_fly_with_deku_leaf_indoors and can_defeat_molgera
= can_complete_all_memory_dungeons_and_bosses | can_complete_memory_dragon_roost_cavern_and_gohma and can_complete_memory_forbidden_woods_and_kalle_demos and can_defeat_jalhalla and can_complete_memory_wind_temple_and_molgera
= can_unlock_ganons_tower_four_boss_door | can_complete_all_memory_dungeons_and_bosses or rematch_skipped
= can_reach_ganons_tower_phantom_ganon_room | can_access_ganons_tower and can_unlock_ganons_tower_four_boss_door
= can_defeat_moblins | Sword or Bow or Bombs or Skull_Hammer
= can_defeat_darknuts_easily | Sword or light_arrows
= can_unlock_puppet_ganon_door | can_defeat_moblins and can_defeat_darknuts_easily
= can_defeat_puppet_ganon | light_arrows and Boomerang
= can_reach_and_defeat_puppet_ganon | can_reach_ganons_tower_phantom_ganon_room and light_arrows and can_unlock_puppet_ganon_door and can_defeat_puppet_ganon
= can_reach_and_defeat_ganondorf | can_reach_and_defeat_puppet_ganon and Grappling_Hook and Hookshot and Sword
= fire_arrows | Bow(2) and Magic_Meter
= can_access_inner_entrance_in_ice_ring_isle_secret_cave | fire_arrows and Iron_Boots
= can_cut_down_outset_trees | Sword or Boomerang or Skull_Hammer
= can_fly_with_deku_leaf_outdoors | Deku_Leaf and Magic_Meter
= can_access_secret_cave_entrance_on_outset_island | ((can_cut_down_outset_trees and can_fly_with_deku_leaf_outdoors) or Hookshot) and Power_Bracelets
= can_defeat_keese | Sword or Hookshot or Grappling_Hook or Boomerang or Bow or Bombs or Skull_Hammer
= can_defeat_miniblins | Sword or Grappling_Hook or Boomerang or Bow or Bombs or Skull_Hammer
= can_defeat_red_chuchus | Sword or Skull_Hammer or Bombs or Bow
= can_defeat_magtails | Sword or Skull_Hammer or Boomerang or Hookshot or Bombs or Grappling_Hook or Bow
= can_defeat_peahats | Boomerang or (Hookshot and Sword) or (Deku_Leaf and Sword) or Skull_Hammer or Bow or Bombs
= can_defeat_boko_babas | Sword or Boomerang or Skull_Hammer or Bow or Hookshot or Bombs or (Deku_Leaf and Grappling_Hook)
= can_defeat_mothulas | Sword or Bow or Bombs or Skull_Hammer
= can_defeat_winged_mothulas | Sword or Bow or Bombs or Skull_Hammer
= can_defeat_wizzrobes | Sword or Bow or Hookshot or Bombs or Skull_Hammer
= can_defeat_armos | Sword or Bow or Bombs or Skull_Hammer or Hookshot
= can_defeat_yellow_chuchus | (Boomerang and Sword) or Bow or Bombs or (Deku_Leaf and Sword) or Skull_Hammer
= can_defeat_red_bubbles | Sword or Skull_Hammer or Bow or Bombs or ((Deku_Leaf or Hookshot) and Grappling_Hook)
= can_defeat_darknuts | Sword or light_arrows or Skull_Hammer
= can_reach_earth_temple_sun_statue_room | Power_Bracelets and Command_Melody and can_defeat_red_chuchus
= can_reach_earth_temple_basement | can_reach_earth_temple_sun_statue_room and Command_Melody and Shield(2)
= can_reach_earth_temple_redead_hub_room | can_reach_earth_temple_basement and Earth_Gods_Lyric
= can_reach_earth_temple_third_crypt | can_reach_earth_temple_redead_hub_room and (Command_Melody or Shield(2)) and Power_Bracelets and Skull_Hammer and Earth_Temple_Small_Key(3) and can_defeat_red_bubbles and Command_Melody and Shield(2)
= can_reach_earth_temple_tall_vine_room | can_reach_earth_temple_third_crypt and Earth_Gods_Lyric
= ice_arrows | Bow(2) and Magic_Meter
= can_defeat_blue_bubbles | ice_arrows or Bombs or ((Deku_Leaf or Hookshot) and (Sword or Bow or Grappling_Hook or Skull_Hammer))
= can_access_dungeon_entrance_on_gale_isle | Iron_Boots and Skull_Hammer
= can_reach_wind_temple_kidnapping_room | can_access_dungeon_entrance_on_gale_isle and Command_Melody and Iron_Boots and can_fly_with_deku_leaf_indoors
= can_access_secret_cave_entrance_on_shark_island | Iron_Boots and Skull_Hammer
= can_defeat_stalfos | Sword or Bombs or Skull_Hammer or light_arrows
= can_defeat_morths | Sword or Boomerang or Bow or Hookshot
= can_defeat_kargarocs | Sword or Boomerang or Bow or Skull_Hammer or Bombs
= can_farm_knights_crests | Grappling_Hook and Spoils_Bag and ((can_access_inner_entrance_in_ice_ring_isle_secret_cave and fire_arrows) or (can_access_secret_cave_entrance_on_outset_island and can_defeat_keese and can_defeat_miniblins and can_defeat_red_chuchus and can_defeat_magtails and can_defeat_peahats and can_defeat_boko_babas and can_defeat_mothulas and can_defeat_winged_mothulas and can_defeat_wizzrobes and can_defeat_armos and can_defeat_yellow_chuchus and can_defeat_red_bubbles and can_defeat_darknuts and (Grappling_Hook or Sword or Skull_Hammer)) or (can_reach_earth_temple_tall_vine_room and Power_Bracelets and Command_Melody and Shield(2) and can_defeat_blue_bubbles and can_defeat_darknuts and can_defeat_darknuts_easily) or (can_reach_wind_temple_kidnapping_room and Iron_Boots and Deku_Leaf and Wind_Gods_Aria and can_defeat_darknuts and can_defeat_darknuts_easily) or (can_access_secret_cave_entrance_on_shark_island and can_defeat_miniblins) or (Power_Bracelets and can_defeat_armos and can_defeat_wizzrobes and can_defeat_darknuts and can_defeat_darknuts_easily) or (Hookshot and can_defeat_stalfos and can_defeat_wizzrobes and can_defeat_red_chuchus and can_defeat_keese and can_defeat_morths and can_defeat_kargarocs and can_defeat_darknuts and can_defeat_darknuts_easily) or all_8_triforce_shards)
= can_access_forest_of_fairies | can_cut_down_outset_trees and can_fly_with_deku_leaf_outdoors
= can_move_boulders | Bombs or Power_Bracelets
= can_access_fairy_fountain_entrance_on_outset_island | can_access_forest_of_fairies and can_move_boulders
= can_defeat_redeads | Sword or light_arrows or Skull_Hammer or Bombs
= chart_for_island_44 | Triforce_Chart_4 and Wallet
= can_farm_green_chu_jelly | Grappling_Hook and Spoils_Bag
= can_get_blue_chu_jelly_from_blue_chuchus | can_defeat_yellow_chuchus or Grappling_Hook
= can_access_inner_entrance_in_cliff_plateau_isles_secret_cave | can_defeat_boko_babas and can_fly_with_deku_leaf_indoors
= can_access_secret_cave_entrance_on_boating_course | can_fly_with_deku_leaf_outdoors or Hookshot
= can_obtain_15_blue_chu_jelly | can_get_blue_chu_jelly_from_blue_chuchus and (can_move_boulders or Hookshot or Bombs or Grappling_Hook or (can_access_secret_cave_entrance_on_shark_island and can_fly_with_deku_leaf_outdoors) or can_access_inner_entrance_in_cliff_plateau_isles_secret_cave or Deku_Leaf or can_access_secret_cave_entrance_on_boating_course) and Spoils_Bag
= can_farm_joy_pendants | Grappling_Hook and Spoils_Bag
= can_access_forest_haven | Grappling_Hook or can_fly_with_deku_leaf_outdoors
= can_farm_skull_necklaces | Grappling_Hook and Spoils_Bag
= can_farm_golden_feathers | Grappling_Hook and Spoils_Bag
= can_cut_grass | Sword or Skull_Hammer or Boomerang or Bombs
= can_cut_down_hanging_drc_platform | Sword or Bombs or Bow or Skull_Hammer
= can_reach_dragon_roost_cavern_gaping_maw | Dragon_Roost_Cavern_Small_Key and Dragon_Roost_Cavern_Small_Key(4) and can_cut_down_hanging_drc_platform
= can_stun_magtails | Sword or Skull_Hammer or Boomerang or Hookshot or Bombs or Grappling_Hook or Bow
= can_reach_dragon_roost_cavern_boss_stairs | Dragon_Roost_Cavern_Small_Key(4) and (Grappling_Hook or can_fly_with_deku_leaf_indoors or Hookshot or ice_arrows)
= can_access_boss_entrance_in_dragon_roost_cavern | can_reach_dragon_roost_cavern_boss_stairs and Dragon_Roost_Cavern_Big_Key
= can_access_dungeon_entrance_in_forest_haven_sector | can_access_forest_haven and Grappling_Hook and can_fly_with_deku_leaf_outdoors and (can_cut_grass or Magic_Meter(2))
= can_defeat_door_flowers | Boomerang or Bow or Bombs or Hookshot
= can_access_miniboss_entrance_in_forbidden_woods | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and can_defeat_boko_babas and Grappling_Hook and Forbidden_Woods_Small_Key
= can_destroy_seeds_hanging_by_vines | Boomerang or Bow or Bombs or Hookshot
= can_access_boss_entrance_in_forbidden_woods | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and can_defeat_boko_babas and (can_defeat_door_flowers or Grappling_Hook) and can_defeat_mothulas and Forbidden_Woods_Big_Key
= chart_for_island_23 | Triforce_Chart_1 and Wallet
= can_access_dungeon_entrance_in_tower_of_the_gods_sector | Dins_Pearl and Farores_Pearl and Nayrus_Pearl
= can_reach_tower_of_the_gods_second_floor | can_access_dungeon_entrance_in_tower_of_the_gods_sector and Bombs and Tower_of_the_Gods_Small_Key and can_defeat_yellow_chuchus
= can_access_miniboss_entrance_in_tower_of_the_gods | can_reach_tower_of_the_gods_second_floor and (Grappling_Hook or can_fly_with_deku_leaf_indoors) and (Command_Melody or Bow)
= can_bring_west_servant_of_the_tower | (Grappling_Hook or can_fly_with_deku_leaf_indoors) and Command_Melody and Bow
= can_bring_north_servant_of_the_tower | Tower_of_the_Gods_Small_Key(2) and can_fly_with_deku_leaf_indoors and Command_Melody
= can_reach_tower_of_the_gods_third_floor | can_reach_tower_of_the_gods_second_floor and can_bring_west_servant_of_the_tower and can_bring_north_servant_of_the_tower
= can_access_boss_entrance_in_tower_of_the_gods | can_reach_tower_of_the_gods_third_floor and can_defeat_armos and Tower_of_the_Gods_Big_Key
= can_defeat_gohdan | Bow and Bombs
= can_reach_and_defeat_phantom_ganon | Bombs and Sword(2)
= can_get_inside_forsaken_fortress | Bombs and Skull_Hammer
= can_defeat_bokoblins | Sword or Bow or Bombs or Skull_Hammer
= can_access_boss_entrance_in_forsaken_fortress | can_get_inside_forsaken_fortress and Skull_Hammer and (can_fly_with_deku_leaf_indoors or Hookshot) and (can_defeat_bokoblins or can_fly_with_deku_leaf_outdoors or Grappling_Hook)
= can_destroy_cannons | Bombs or Boomerang
= can_defeat_big_octos | Bow or Bombs or Boomerang
= can_defeat_bombchus | Sword or Bow or Boomerang or Skull_Hammer or Grappling_Hook
= can_reach_earth_temple_right_path | can_reach_earth_temple_sun_statue_room and Command_Melody and Skull_Hammer
= can_reach_earth_temple_left_path | can_reach_earth_temple_sun_statue_room and Earth_Temple_Small_Key(2)
= can_defeat_floormasters | Sword or Bow
= can_reach_earth_temple_moblins_and_poes_room | can_reach_earth_temple_left_path and fire_arrows and Power_Bracelets and can_defeat_floormasters and (Command_Melody or Shield(2))
= can_access_miniboss_entrance_in_earth_temple | can_reach_earth_temple_moblins_and_poes_room and Earth_Temple_Small_Key(3)
= can_access_boss_entrance_in_earth_temple | can_reach_earth_temple_tall_vine_room and Earth_Temple_Big_Key
= can_reach_end_of_wind_temple_many_cyclones_room | can_reach_wind_temple_kidnapping_room and ((Iron_Boots and Deku_Leaf and can_fly_with_deku_leaf_indoors and can_cut_grass) or (Hookshot and can_defeat_blue_bubbles and can_fly_with_deku_leaf_indoors))
= can_open_wind_temple_upper_giant_grate | can_reach_end_of_wind_temple_many_cyclones_room and Iron_Boots
= can_access_miniboss_entrance_in_wind_temple | can_open_wind_temple_upper_giant_grate and Wind_Temple_Small_Key(2)
= can_remove_peahat_armor | Boomerang or Hookshot or Deku_Leaf or Skull_Hammer or Bow or Bombs
= can_activate_wind_temple_giant_fan | can_open_wind_temple_upper_giant_grate and Command_Melody
= can_open_wind_temple_lower_giant_grate | can_reach_wind_temple_kidnapping_room and Hookshot and can_defeat_blue_bubbles
= can_reach_wind_temple_tall_basement_room | can_open_wind_temple_upper_giant_grate and can_open_wind_temple_lower_giant_grate and Wind_Temple_Small_Key(2)
= can_access_boss_entrance_in_wind_temple | can_reach_wind_temple_tall_basement_room and Hookshot and Iron_Boots and Command_Melody and Wind_Gods_Aria and Wind_Temple_Big_Key
= can_access_secret_cave_entrance_on_private_oasis | Delivery_Bag and Cabana_Deed and Grappling_Hook
= can_access_secret_cave_entrance_on_angular_isles | can_fly_with_deku_leaf_outdoors or Hookshot
= can_hit_diamond_switches_at_range | Boomerang or Bow or Hookshot
= can_defeat_miniblins_easily | Sword or Boomerang or Bow or Bombs or Skull_Hammer
= chart_for_island_31 | Triforce_Chart_3 and Wallet
= can_access_fairy_fountain_entrance_on_southern_fairy_island | Bombs or fire_arrows
= can_defeat_12_eye_big_octos | (Bow and Quiver) or light_arrows or Bombs or Boomerang
= chart_for_island_42 | Triforce_Chart_5 and Wallet
= chart_for_island_6 | Triforce_Chart_7 and Wallet
= chart_for_island_46 | Triforce_Chart_8 and Wallet
= chart_for_island_4 | Triforce_Chart_2 and Wallet
= chart_for_island_32 | Triforce_Chart_6 and Wallet
= can_defeat_seahats | Boomerang or Bow or Hookshot or Bombs

@ Start
> Outset Island
> Windfall Island
> Dragon Roost Island
> Dragon Roost Cavern
> Forest Haven
> Forbidden Woods
> Greatfish Isle
> Tower of the Gods
> Hyrule
> Forsaken Fortress
> Mother and Child Isles
> Fire Mountain
> Ice Ring Isle
> Headstone Island
> Earth Temple
> Wind Temple
> Ganon's Tower
> Mailbox
> The Great Sea
> Private Oasis
> Spectacle Island
> Needle Rock Isle
> Angular Isles
> Boating Course
> Stone Watcher Island
> Islet of Steel
> Overlook Island
> Bird's Peak Rock
> Pawprint Isle
> Thorned Fairy Island
> Eastern Fairy Island
> Western Fairy Island
> Southern Fairy Island
> Northern Fairy Island
> Tingle Island
> Diamond Steppe Island
> Bomb Island
> Rock Spire Isle
> Shark Island
> Cliff Plateau Isles
> Crescent Moon Island
> Horseshoe Island
> Flight Control Platform
> Star Island
> Star Belt Archipelago
> Five-Star Isles
> Seven-Star Isles
> Cyclops Reef
> Two-Eye Reef
> Three-Eye Reef
> Four-Eye Reef
> Five-Eye Reef
> Six-Eye Reef
> Forsaken Fortress Sector
> Gale Isle
> Northern Triangle Island
> Tower of the Gods Sector
> Eastern Triangle Island
> Southern Triangle Island
! Won | can_reach_and_defeat_ganondorf

@ Outset Island
* Outset Island - Underneath Link's House | c 0 5 | Orange Rupee | 
* Outset Island - Mesa the Grasscutter's House | c 1 4 | Red Rupee | 
* Outset Island - Orca - Give 10 Knight's Crests | x Orca - Give 10 Knight's Crests | Hurricane Spin | Spoils_Bag and can_farm_knights_crests and Sword and Magic_Meter | errand
* Outset Island - Orca - Hit 500 Times | x Orca - Hit 500 Times | Piece of Heart | Sword | junk
* Outset Island - Great Fairy | x Outset Island - Great Fairy | Wallet | can_access_fairy_fountain_entrance_on_outset_island | fairy
* Outset Island - Jabun's Cave | x Jabun's Cave | Nayru's Pearl | Bombs
* Outset Island - Dig up Black Soil | x Dig up Black Soil | Piece of Heart | Bait_Bag and Power_Bracelets
* Outset Island - Savage Labyrinth - Floor 30 | c 2 B | Triforce Chart 6 | can_access_secret_cave_entrance_on_outset_island and can_defeat_keese and can_defeat_miniblins and can_defeat_red_chuchus and can_defeat_magtails and can_defeat_peahats and can_defeat_boko_babas and can_defeat_mothulas and can_defeat_winged_mothulas and can_defeat_wizzrobes and can_defeat_armos and can_defeat_yellow_chuchus and can_defeat_red_bubbles and can_defeat_darknuts and (Grappling_Hook or Sword or Skull_Hammer) | labyrinth
* Outset Island - Savage Labyrinth - Floor 50 | c 3 C | Piece of Heart | can_access_secret_cave_entrance_on_outset_island and can_defeat_keese and can_defeat_miniblins and can_defeat_red_chuchus and can_defeat_magtails and can_defeat_peahats and can_defeat_boko_babas and can_defeat_mothulas and can_defeat_winged_mothulas and can_defeat_wizzrobes and can_defeat_armos and can_defeat_yellow_chuchus and can_defeat_red_bubbles and can_defeat_darknuts and (Grappling_Hook or Sword or Skull_Hammer) and Shield(2) and can_defeat_redeads and can_defeat_blue_bubbles and can_defeat_stalfos and Skull_Hammer | labyrinth
* Outset Island - Sunken Treasure | w 2C | Triforce Shard 4 | Grappling_Hook and chart_for_island_44 | shard

@ Windfall Island
* Windfall Island - Jail - Tingle - First Gift | x Jail - Tingle - First Gift | Tingle Tuner | 
* Windfall Island - Jail - Tingle - Second Gift | x Jail - Tingle - Second Gift | Tingle's Chart | 
* Windfall Island - Jail - Maze Chest | c 4 0 | Picto Box | 
* Windfall Island - Chu Jelly Juice Shop - Give 15 Green Chu Jelly | x Chu Jelly Juice Shop - Give 15 Green Chu Jelly | Orange Rupee | can_farm_green_chu_jelly | errand
* Windfall Island - Chu Jelly Juice Shop - Give 15 Blue Chu Jelly | x Chu Jelly Juice Shop - Give 15 Blue Chu Jelly | Orange Rupee | can_obtain_15_blue_chu_jelly | errand
* Windfall Island - Ivan - Catch Killer Bees | x Ivan - Catch Killer Bees | Piece of Heart |  | errand
* Windfall Island - Mrs. Marie - Catch Killer Bees | x Mrs. Marie - Catch Killer Bees | Purple Rupee |  | errand
* Windfall Island - Mrs. Marie - Give 1 Joy Pendant | x Mrs. Marie - Give 1 Joy Pendant | Red Rupee | Spoils_Bag | errand
* Windfall Island - Mrs. Marie - Give 21 Joy Pendants | x Mrs. Marie - Give 21 Joy Pendants | Cabana Deed | Spoils_Bag and can_farm_joy_pendants | errand
* Windfall Island - Mrs. Marie - Give 40 Joy Pendants | x Mrs. Marie - Give 40 Joy Pendants | Hero's Charm | Spoils_Bag and can_farm_joy_pendants | errand
* Windfall Island - Lenzo's House - Left Chest | c 5 1 | Treasure Chart 29 | Picto_Box | errand
* Windfall Island - Lenzo's House - Right Chest | c 5 2 | Purple Rupee | Picto_Box | errand
* Windfall Island - Lenzo's House - Become Lenzo's Assistant | x Lenzo's House - Become Lenzo's Assistant | Joy Pendant | Picto_Box | errand
* Windfall Island - Lenzo's House - Bring Forest Firefly | x Lenzo's House - Bring Forest Firefly | Picto Box | Picto_Box and Bottle and can_access_forest_haven | errand
* Windfall Island - House of Wealth Chest | c 6 3 | Red Rupee | 
* Windfall Island - Maggie's Father - Give 20 Skull Necklaces | x Maggie's Father - Give 20 Skull Necklaces | Treasure Chart 2 | Spoils_Bag and can_farm_skull_necklaces | errand
* Windfall Island - Maggie - Free Item | x Maggie - Free Item | Maggie's Letter | 
* Windfall Island - Maggie - Delivery Reward | x Maggie - Delivery Reward | Piece of Heart | Delivery_Bag and Moblins_Letter | errand
* Windfall Island - Cafe Bar - Postman | x Cafe Bar - Postman | Moblin's Letter | Delivery_Bag and Maggies_Letter | errand
* Windfall Island - Kreeb - Light Up Lighthouse | x Kreeb - Light Up Lighthouse | Piece of Heart | fire_arrows | errand
* Windfall Island - Transparent Chest | s B A | Piece of Heart | fire_arrows and (can_fly_with_deku_leaf_outdoors or Hookshot) | errand
* Windfall Island - Tott - Teach Rhythm | x Tott - Teach Rhythm | Song of Passing | 
* Windfall Island - Pirate Ship | c 7 5 | Bombs |  | prize
* Windfall Island - 5 Rupee Auction | x 5 Rupee Auction | Treasure Chart 18 |  | prize
* Windfall Island - 40 Rupee Auction | x 40 Rupee Auction | Joy Pendant |  | prize
* Windfall Island - 60 Rupee Auction | x 60 Rupee Auction | Treasure Chart 38 |  | prize
* Windfall Island - 80 Rupee Auction | x 80 Rupee Auction | Piece of Heart |  | prize
* Windfall Island - Zunari - Stock Exotic Flower in Zunari's Shop | x Zunari - Stock Exotic Flower in Zunari's Shop | Magic Armor | Delivery_Bag | errand
* Windfall Island - Sam - Decorate the Town | x Sam - Decorate the Town | Piece of Heart | Delivery_Bag | errand
* Windfall Island - Kane - Place Shop Guru Statue on Gate | x Kane - Place Shop Guru Statue on Gate | Purple Rupee | Delivery_Bag | junk
* Windfall Island - Kane - Place Postman Statue on Gate | x Kane - Place Postman Statue on Gate | Purple Rupee | Delivery_Bag | junk
* Windfall Island - Kane - Place Six Flags on Gate | x Kane - Place Six Flags on Gate | Red Rupee | Delivery_Bag | junk
* Windfall Island - Kane - Place Six Idols on Gate | x Kane - Place Six Idols on Gate | Red Rupee | Delivery_Bag | junk
* Windfall Island - Mila - Follow the Thief | x Mila - Follow the Thief | Bottle |  | errand
* Windfall Island - Battlesquid - First Prize | x Battlesquid - First Prize | Piece of Heart |  | prize
* Windfall Island - Battlesquid - Second Prize | x Battlesquid - Second Prize | Treasure Chart 7 |  | prize
* Windfall Island - Battlesquid - Under 20 Shots Prize | x Battlesquid - Under 20 Shots Prize | Treasure Chart 23 |  | prize
* Windfall Island - Pompie and Vera - Secret Meeting Photo | x Pompie and Vera - Secret Meeting Photo | Treasure Chart 24 | Picto_Box | errand
* Windfall Island - Kamo - Full Moon Photo | x Kamo - Full Moon Photo | Treasure Chart 31 | Picto_Box(2) and Song_of_Passing | errand
* Windfall Island - Minenco - Miss Windfall Photo | x Minenco - Miss Windfall Photo | Treasure Chart 33 | Picto_Box(2) | errand
* Windfall Island - Linda and Anton | x Linda and Anton | Piece of Heart | Picto_Box(2) and Song_of_Passing | errand
* Windfall Island - Sunken Treasure | w B | Green Rupee | Grappling_Hook and Treasure_Chart_18 | sunken

@ Dragon Roost Island
* Dragon Roost Island - Wind Shrine | x Wind Shrine | Silver Rupee | 
* Dragon Roost Island - Rito Aerie - Give Hoskit 20 Golden Feathers | x Rito Aerie - Give Hoskit 20 Golden Feathers | Orange Rupee | Spoils_Bag and can_farm_golden_feathers | errand
* Dragon Roost Island - Chest on Top of Boulder | s D 8 | Silver Rupee | Bow or Bait_Bag or Boomerang or Bombs
* Dragon Roost Island - Fly Across Platforms Around Island | s D 9 | Orange Rupee | can_fly_with_deku_leaf_outdoors and (can_cut_grass or Magic_Meter(2))
* Dragon Roost Island - Rito Aerie - Mail Sorting | x Rito Aerie - Mail Sorting | Note to Mom |  | prize
* Dragon Roost Island - Secret Cave | c 8 0 | Purple Rupee | can_move_boulders and can_defeat_keese and can_defeat_red_chuchus | cave
* Dragon Roost Island - Sunken Treasure | w D | Silver Rupee | Grappling_Hook and Treasure_Chart_39 | sunken

@ Dragon Roost Cavern | Dragon Roost Cavern
* Dragon Roost Cavern - First Room | c 9 0 | Dragon Roost Cavern Small Key | 
* Dragon Roost Cavern - Alcove With Water Jugs | c 9 2 | Dragon Roost Cavern Dungeon Map | Dragon_Roost_Cavern_Small_Key
* Dragon Roost Cavern - Water Jug on Upper Shelf | x Water Jug on Upper Shelf | Joy Pendant | Dragon_Roost_Cavern_Small_Key | hidden
* Dragon Roost Cavern - Boarded Up Chest | c 9 1 | Dragon Roost Cavern Small Key | Dragon_Roost_Cavern_Small_Key
* Dragon Roost Cavern - Chest Across Lava Pit | c 9 D | Treasure Chart 11 | Dragon_Roost_Cavern_Small_Key(2) and (Grappling_Hook or can_fly_with_deku_leaf_indoors)
* Dragon Roost Cavern - Rat Room | c 9 E | Dragon Roost Cavern Compass | Dragon_Roost_Cavern_Small_Key(2)
* Dragon Roost Cavern - Rat Room Boarded Up Chest | c 9 3 | Dragon Roost Cavern Small Key | Dragon_Roost_Cavern_Small_Key(2)
* Dragon Roost Cavern - Bird's Nest | x Bird's Nest | Dragon Roost Cavern Small Key | Dragon_Roost_Cavern_Small_Key(3)
* Dragon Roost Cavern - Dark Room | c 9 4 | Joy Pendant | Dragon_Roost_Cavern_Small_Key(4)
* Dragon Roost Cavern - Tingle Chest in Hub Room | c 9 10 | Yellow Rupee | Dragon_Roost_Cavern_Small_Key(4) and Bombs | tingle
* Dragon Roost Cavern - Pot on Upper Shelf in Pot Room | x Pot on Upper Shelf in Pot Room | Joy Pendant | Dragon_Roost_Cavern_Small_Key(4) | hidden
* Dragon Roost Cavern - Pot Room Chest | c 9 6 | Treasure Chart 39 | Dragon_Roost_Cavern_Small_Key(4)
* Dragon Roost Cavern - Miniboss | x Miniboss | Grappling Hook | Dragon_Roost_Cavern_Small_Key(4)
* Dragon Roost Cavern - Under Rope Bridge | c 9 7 | Joy Pendant | Dragon_Roost_Cavern_Small_Key(4) and (Grappling_Hook or can_fly_with_deku_leaf_outdoors)
* Dragon Roost Cavern - Tingle Statue Chest | c 9 F | Dragon Tingle Statue | can_reach_dragon_roost_cavern_gaping_maw and Grappling_Hook and Bombs | tingle
* Dragon Roost Cavern - Big Key Chest | c 9 C | Dragon Roost Cavern Big Key | can_reach_dragon_roost_cavern_gaping_maw and Grappling_Hook and can_stun_magtails
* Dragon Roost Cavern - Boss Stairs Right Chest | c 9 B | Knight's Crest | can_reach_dragon_roost_cavern_boss_stairs
* Dragon Roost Cavern - Boss Stairs Left Chest | c 9 A | Yellow Rupee | can_reach_dragon_roost_cavern_boss_stairs
* Dragon Roost Cavern - Boss Stairs Right Pot | x Boss Stairs Right Pot | Joy Pendant | can_reach_dragon_roost_cavern_boss_stairs | hidden
* Dragon Roost Cavern - Gohma Heart Container | x Dragon Roost Cavern - Gohma Heart Container | Heart Container | can_access_boss_entrance_in_dragon_roost_cavern and Grappling_Hook

@ Forest Haven
* Forest Haven - On Tree Branch | x On Tree Branch | Deku Leaf | can_access_forest_haven and Grappling_Hook
* Forest Haven - Small Island Chest | s 29 7 | Treasure Chart 3 | can_access_forest_haven and Grappling_Hook and can_fly_with_deku_leaf_outdoors and (can_cut_grass or Magic_Meter(2))
* Forest Haven - Sunken Treasure | w 29 | Piece of Heart | Grappling_Hook and Treasure_Chart_31 | sunken

@ Forbidden Woods | Forbidden Woods
* Forbidden Woods - First Room | c A 0 | Forbidden Woods Dungeon Map | can_access_dungeon_entrance_in_forest_haven_sector
* Forbidden Woods - Inside Hollow Tree's Mouth | c A 1 | Knight's Crest | can_access_dungeon_entrance_in_forest_haven_sector and (can_defeat_door_flowers or can_defeat_boko_babas)
* Forbidden Woods - Climb to Top Using Boko Baba Bulbs | c A 2 | Treasure Chart 1 | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and can_defeat_door_flowers
* Forbidden Woods - Pot High Above Hollow Tree | x Pot High Above Hollow Tree | Joy Pendant | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors | hidden
* Forbidden Woods - Hole in Tree | c A 6 | Red Rupee | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and can_defeat_boko_babas
* Forbidden Woods - Morth Pit | c A 8 | Yellow Rupee | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and can_defeat_boko_babas and Grappling_Hook
* Forbidden Woods - Vine Maze Left Chest | c A 7 | Forbidden Woods Compass | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and can_defeat_boko_babas and Grappling_Hook
* Forbidden Woods - Vine Maze Right Chest | c A 5 | Forbidden Woods Small Key | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and can_defeat_boko_babas and Grappling_Hook
* Forbidden Woods - Highest Pot in Vine Maze | x Highest Pot in Vine Maze | Joy Pendant | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and can_defeat_boko_babas and Grappling_Hook | hidden
* Forbidden Woods - Tall Room Before Miniboss | c A C | Joy Pendant | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and can_defeat_boko_babas and Grappling_Hook and Forbidden_Woods_Small_Key and can_defeat_peahats
* Forbidden Woods - Mothula Miniboss Room | c B A | Boomerang | can_access_miniboss_entrance_in_forbidden_woods and can_defeat_winged_mothulas
* Forbidden Woods - Past Seeds Hanging by Vines | c A 3 | Joy Pendant | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and can_defeat_boko_babas and Grappling_Hook and Forbidden_Woods_Small_Key and can_defeat_door_flowers and can_destroy_seeds_hanging_by_vines
* Forbidden Woods - Chest Across Red Hanging Flower | c A B | Yellow Rupee | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and can_defeat_boko_babas and Grappling_Hook and Boomerang
* Forbidden Woods - Tingle Statue Chest | c A F | Forbidden Tingle Statue | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and Grappling_Hook and Boomerang | tingle
* Forbidden Woods - Chest in Locked Tree Trunk | c A 9 | Treasure Chart 15 | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and can_defeat_boko_babas and Grappling_Hook and Boomerang
* Forbidden Woods - Big Key Chest | c A 4 | Forbidden Woods Big Key | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and can_defeat_boko_babas and Grappling_Hook and Boomerang
* Forbidden Woods - Double Mothula Room | c A E | Joy Pendant | can_access_dungeon_entrance_in_forest_haven_sector and can_fly_with_deku_leaf_indoors and can_defeat_boko_babas and (can_defeat_door_flowers or Grappling_Hook) and can_defeat_mothulas
* Forbidden Woods - Kalle Demos Heart Container | x Forbidden Woods - Kalle Demos Heart Container | Heart Container | can_access_boss_entrance_in_forbidden_woods and Boomerang

@ Greatfish Isle
* Greatfish Isle - Hidden Chest | s 17 6 | Piece of Heart | can_fly_with_deku_leaf_outdoors
* Greatfish Isle - Sunken Treasure | w 17 | Triforce Shard 1 | Grappling_Hook and chart_for_island_23 | shard

@ Tower of the Gods | Tower of the Gods
* Tower of the Gods - Chest Behind Bombable Walls | c C 2 | Tower of the Gods Dungeon Map | can_access_dungeon_entrance_in_tower_of_the_gods_sector and Bombs
* Tower of the Gods - Pot Behind Bombable Walls | x Pot Behind Bombable Walls | Joy Pendant | can_access_dungeon_entrance_in_tower_of_the_gods_sector and Bombs | hidden
* Tower of the Gods - Hop Across Floating Boxes | c C 1 | Tower of the Gods Small Key | can_access_dungeon_entrance_in_tower_of_the_gods_sector
* Tower of the Gods - Light Two Torches | c C A | Joy Pendant | can_access_dungeon_entrance_in_tower_of_the_gods_sector and Bombs
* Tower of the Gods - Skulls Room Chest | c C 3 | Tower of the Gods Compass | can_access_dungeon_entrance_in_tower_of_the_gods_sector and Bombs
* Tower of the Gods - Shoot Eye Above Skulls Room Chest | c C 9 | Treasure Chart 6 | can_access_dungeon_entrance_in_tower_of_the_gods_sector and Bombs and Bow
* Tower of the Gods - Tingle Statue Chest | c C F | Goddess Tingle Statue | can_reach_tower_of_the_gods_second_floor and Bombs | tingle
* Tower of the Gods - First Chest Guarded by Armos Knights | c C 6 | Joy Pendant | can_reach_tower_of_the_gods_second_floor and Bow
* Tower of the Gods - Stone Tablet | x Stone Tablet | Command Melody | can_reach_tower_of_the_gods_second_floor
* Tower of the Gods - Darknut Miniboss Room | c D 5 | Bow | can_access_miniboss_entrance_in_tower_of_the_gods and can_defeat_darknuts
* Tower of the Gods - Second Chest Guarded by Armos Knights | c C 8 | Treasure Chart 30 | can_reach_tower_of_the_gods_second_floor and Bombs
* Tower of the Gods - Floating Platforms Room | c C 4 | Tower of the Gods Small Key | can_reach_tower_of_the_gods_second_floor and Bow
* Tower of the Gods - Top of Floating Platforms Room | c C B | Joy Pendant | can_reach_tower_of_the_gods_second_floor and Bow
* Tower of the Gods - Eastern Pot in Big Key Chest Room | x Eastern Pot in Big Key Chest Room | Joy Pendant | can_reach_tower_of_the_gods_third_floor | hidden
* Tower of the Gods - Big Key Chest | c C 0 | Tower of the Gods Big Key | can_reach_tower_of_the_gods_third_floor
* Tower of the Gods - Gohdan Heart Container | x Tower of the Gods - Gohdan Heart Container | Heart Container | can_access_boss_entrance_in_tower_of_the_gods and can_defeat_gohdan

@ Hyrule
* Hyrule - Master Sword Chamber | x Master Sword Chamber | Sword | all_8_triforce_shards and can_defeat_darknuts_easily

@ Forsaken Fortress | Forsaken Fortress
* Forsaken Fortress - Phantom Ganon | s 1 10 | Skull Hammer | can_reach_and_defeat_phantom_ganon
* Forsaken Fortress - Chest Outside Upper Jail Cell | c E 0 | Forsaken Fortress Dungeon Map | can_get_inside_forsaken_fortress and (can_fly_with_deku_leaf_indoors or Hookshot)
* Forsaken Fortress - Chest Inside Lower Jail Cell | c E 3 | Piece of Heart | can_get_inside_forsaken_fortress
* Forsaken Fortress - Chest Guarded By Bokoblin | c E 2 | Forsaken Fortress Compass | can_get_inside_forsaken_fortress
* Forsaken Fortress - Chest on Bed | c E 1 | Yellow Rupee | can_get_inside_forsaken_fortress
* Forsaken Fortress - Helmaroc King Heart Container | x Forsaken Fortress - Helmaroc King Heart Container | Heart Container | can_access_boss_entrance_in_forsaken_fortress and Skull_Hammer

@ Mother and Child Isles
* Mother and Child Isles - Inside Mother Isle | x Inside Mother Isle | Bow | Ballad_of_Gales
* Mother and Child Isles - Sunken Treasure | w 9 | Silver Rupee | Grappling_Hook and Treasure_Chart_29 | sunken

@ Fire Mountain
* Fire Mountain - Cave - Chest | c 11 0 | Power Bracelets | ice_arrows and can_defeat_magtails | cave
* Fire Mountain - Lookout Platform Chest | s 14 1 | Yellow Rupee |  | sea
* Fire Mountain - Lookout Platform - Destroy the Cannons | s 14 0 | Golden Feather | can_destroy_cannons | sea
* Fire Mountain - Big Octo | o 14 | Orange Rupee | can_defeat_big_octos and Grappling_Hook | sea
* Fire Mountain - Sunken Treasure | w 14 | Silver Rupee | Grappling_Hook and Treasure_Chart_37 | sunken

@ Ice Ring Isle
* Ice Ring Isle - Frozen Chest | s 28 12 | Treasure Chart 36 | fire_arrows
* Ice Ring Isle - Cave - Chest | c 12 1 | Iron Boots | fire_arrows | cave
* Ice Ring Isle - Inner Cave - Chest | c 13 15 | Orange Rupee | can_access_inner_entrance_in_ice_ring_isle_secret_cave and fire_arrows | cave
* Ice Ring Isle - Sunken Treasure | w 28 | Silver Rupee | Grappling_Hook and Treasure_Chart_17 | sunken

@ Headstone Island
* Headstone Island - Top of the Island | x Top of the Island | Piece of Heart | Bait_Bag
* Headstone Island - Submarine | c 14 5 | Treasure Chart 14 | can_defeat_bombchus | sea
* Headstone Island - Sunken Treasure | w 2D | Silver Rupee | Grappling_Hook and Treasure_Chart_40 | sunken

@ Earth Temple | Earth Temple
* Earth Temple - Transparent Chest In Warp Pot Room | c 15 0 | Earth Temple Dungeon Map | Power_Bracelets and Command_Melody
* Earth Temple - Behind Curtain In Warp Pot Room | x Behind Curtain In Warp Pot Room | Joy Pendant | Power_Bracelets and Command_Melody and fire_arrows and (Boomerang or Hookshot) | hidden
* Earth Temple - Transparent Chest in First Crypt | c 15 1 | Earth Temple Small Key | can_reach_earth_temple_right_path and Power_Bracelets and (Command_Melody or Shield(2))
* Earth Temple - Chest Behind Destructible Walls | c 15 C | Joy Pendant | can_reach_earth_temple_right_path and Shield(2)
* Earth Temple - Chest In Three Blocks Room | c 15 2 | Earth Temple Compass | can_reach_earth_temple_left_path and fire_arrows and Power_Bracelets and can_defeat_floormasters and (Command_Melody or Shield(2))
* Earth Temple - Chest Behind Statues | c 15 3 | Joy Pendant | can_reach_earth_temple_moblins_and_poes_room and (Command_Melody or Shield(2))
* Earth Temple - Casket in Second Crypt | x Casket in Second Crypt | Earth Temple Small Key | can_reach_earth_temple_moblins_and_poes_room
* Earth Temple - Stalfos Miniboss Room | c 16 7 | Shield | can_access_miniboss_entrance_in_earth_temple and (can_defeat_stalfos or Hookshot)
* Earth Temple - Tingle Statue Chest | c 15 F | Earth Tingle Statue | can_reach_earth_temple_basement and Bombs | tingle
* Earth Temple - End of Foggy Room With Floormasters | c 15 4 | Earth Temple Small Key | can_reach_earth_temple_redead_hub_room and (Command_Melody or Shield(2))
* Earth Temple - Kill All Floormasters in Foggy Room | c 15 B | Treasure Chart 20 | can_reach_earth_temple_redead_hub_room and (Command_Melody or Shield(2)) and can_defeat_floormasters
* Earth Temple - Behind Curtain Next to Hammer Button | x Behind Curtain Next to Hammer Button | Joy Pendant | can_reach_earth_temple_redead_hub_room and (Command_Melody or Shield(2)) and fire_arrows and (Boomerang or Hookshot) | hidden
* Earth Temple - Chest in Third Crypt | c 15 5 | Red Rupee | can_reach_earth_temple_third_crypt
* Earth Temple - Many Mirrors Room Right Chest | c 15 9 | Purple Rupee | can_reach_earth_temple_tall_vine_room and Command_Melody
* Earth Temple - Many Mirrors Room Left Chest | c 15 A | Joy Pendant | can_reach_earth_temple_tall_vine_room and Power_Bracelets and Command_Melody and Shield(2)
* Earth Temple - Stalfos Crypt Room | c 15 E | Treasure Chart 12 | can_reach_earth_temple_tall_vine_room and can_defeat_stalfos
* Earth Temple - Big Key Chest | c 15 6 | Earth Temple Big Key | can_reach_earth_temple_tall_vine_room and Power_Bracelets and Command_Melody and Shield(2) and can_defeat_blue_bubbles and can_defeat_darknuts
* Earth Temple - Jalhalla Heart Container | x Earth Temple - Jalhalla Heart Container | Heart Container | can_access_boss_entrance_in_earth_temple and can_defeat_jalhalla

@ Wind Temple | Wind Temple
* Wind Temple - Chest Between Two Dirt Patches | c 17 0 | Orange Rupee | can_access_dungeon_entrance_on_gale_isle and Command_Melody
* Wind Temple - Behind Stone Head in Hidden Upper Room | x Behind Stone Head in Hidden Upper Room | Joy Pendant | can_access_dungeon_entrance_on_gale_isle and Command_Melody and Iron_Boots and can_fly_with_deku_leaf_indoors and Hookshot | hidden
* Wind Temple - Tingle Statue Chest | c 17 F | Wind Tingle Statue | can_reach_wind_temple_kidnapping_room and Bombs | tingle
* Wind Temple - Chest Behind Stone Head | c 17 3 | Joy Pendant | can_reach_wind_temple_kidnapping_room and Iron_Boots and Hookshot
* Wind Temple - Chest in Left Alcove | c 17 7 | Joy Pendant | can_reach_wind_temple_kidnapping_room and Iron_Boots and Deku_Leaf
* Wind Temple - Big Key Chest | c 17 8 | Wind Temple Big Key | can_reach_wind_temple_kidnapping_room and Iron_Boots and Deku_Leaf and Wind_Gods_Aria and can_defeat_darknuts
* Wind Temple - Chest In Many Cyclones Room | c 17 B | Wind Temple Dungeon Map | can_reach_wind_temple_kidnapping_room and ((Iron_Boots and Deku_Leaf and can_fly_with_deku_leaf_indoors and (can_cut_grass or Magic_Meter(2))) or (Hookshot and can_defeat_blue_bubbles and can_fly_with_deku_leaf_indoors))
* Wind Temple - Behind Stone Head in Many Cyclones Room | x Behind Stone Head in Many Cyclones Room | Joy Pendant | can_reach_end_of_wind_temple_many_cyclones_room and Hookshot | hidden
* Wind Temple - Chest In Middle Of Hub Room | c 17 D | Wind Temple Compass | can_open_wind_temple_upper_giant_grate
* Wind Temple - Spike Wall Room - First Chest | c 17 9 | Wind Temple Small Key | can_open_wind_temple_upper_giant_grate and Iron_Boots
* Wind Temple - Spike Wall Room - Destroy All Cracked Floors | c 17 A | Treasure Chart 35 | can_open_wind_temple_upper_giant_grate and Iron_Boots
* Wind Temple - Wizzrobe Miniboss Room | c 18 5 | Hookshot | can_access_miniboss_entrance_in_wind_temple and can_defeat_darknuts and can_remove_peahat_armor
* Wind Temple - Chest at Top of Hub Room | c 17 2 | Joy Pendant | can_activate_wind_temple_giant_fan
* Wind Temple - Chest Behind Seven Armos | c 17 4 | Wind Temple Small Key | can_activate_wind_temple_giant_fan and can_defeat_armos
* Wind Temple - Kill All Enemies in Tall Basement Room | c 17 C | Treasure Chart 5 | can_reach_wind_temple_tall_basement_room and can_defeat_stalfos and can_defeat_wizzrobes and can_defeat_morths
* Wind Temple - Molgera Heart Container | x Wind Temple - Molgera Heart Container | Heart Container | can_access_boss_entrance_in_wind_temple and can_defeat_molgera

@ Ganon's Tower
* Ganon's Tower - Maze Chest | c 19 0 | Bow | can_reach_ganons_tower_phantom_ganon_room and Sword(2)

@ Mailbox
* Mailbox - Letter from Hoskit's Girlfriend | x Letter from Hoskit's Girlfriend | Piece of Heart | Spoils_Bag and can_farm_golden_feathers and Song_of_Passing | errand
* Mailbox - Letter from Baito's Mother | x Letter from Baito's Mother | Piece of Heart | Delivery_Bag and Note_to_Mom and Song_of_Passing | errand
* Mailbox - Letter from Baito | x Letter from Baito | Red Rupee | Delivery_Bag and Note_to_Mom and can_access_boss_entrance_in_earth_temple and can_defeat_jalhalla | errand
* Mailbox - Letter from Komali's Father | x Letter from Komali's Father | Piece of Heart | Farores_Pearl | errand
* Mailbox - Letter Advertising Bombs in Beedle's Shop | x Letter Advertising Bombs in Beedle's Shop | Beedle's Chart | Bombs | errand
* Mailbox - Letter Advertising Rock Spire Shop Ship | x Letter Advertising Rock Spire Shop Ship | Green Rupee | Wallet | errand
* Mailbox - Beedle's Silver Membership Reward | x Beedle's Silver Membership Reward | Complimentary ID | (Bait_Bag or Bombs or Bow or Bottle) and Song_of_Passing | member
* Mailbox - Beedle's Gold Membership Reward | x Beedle's Gold Membership Reward | Fill-Up Coupon | (Bait_Bag or Bombs or Bow or Bottle) and Song_of_Passing | member
* Mailbox - Letter from Orca | x Letter from Orca | Red Rupee | can_access_boss_entrance_in_forbidden_woods and Boomerang | errand
* Mailbox - Letter from Grandma | x Letter from Grandma | Red Rupee | Bottle and Song_of_Passing | errand
* Mailbox - Letter from Aryll | x Letter from Aryll | Red Rupee | can_access_boss_entrance_in_forsaken_fortress and Skull_Hammer and Song_of_Passing | errand
* Mailbox - Letter from Tingle | x Letter from Tingle | IN-credible Chart | Wallet and can_access_boss_entrance_in_forsaken_fortress and Skull_Hammer and Song_of_Passing | errand shop

@ The Great Sea
* The Great Sea - Beedle's Shop Ship - 20 Rupee Item | x Beedle's Shop Ship - 20 Rupee Item | Bait Bag | 
* The Great Sea - Salvage Corp Gift | x Salvage Corp Gift | Treasure Chart 34 | 
* The Great Sea - Cyclos | x Cyclos | Ballad of Gales | Bow
* The Great Sea - Goron Trading Reward | x Goron Trading Reward | Piece of Heart | Delivery_Bag | errand shop
* The Great Sea - Withered Trees | x Withered Trees | Piece of Heart | can_access_forest_haven and Bottle and Ballad_of_Gales and can_access_inner_entrance_in_cliff_plateau_isles_secret_cave | errand
* The Great Sea - Ghost Ship | c 1A 15 | Triforce Chart 4 | Ghost_Ship_Chart and Ballad_of_Gales and can_defeat_wizzrobes and can_defeat_redeads and can_defeat_stalfos

@ Private Oasis
* Private Oasis - Chest at Top of Waterfall | s 21 13 | Treasure Chart 27 | Hookshot or can_fly_with_deku_leaf_outdoors
* Private Oasis - Cabana Labyrinth - Lower Floor Chest | c 1D 16 | Orange Rupee | can_access_secret_cave_entrance_on_private_oasis and Skull_Hammer | cave
* Private Oasis - Cabana Labyrinth - Upper Floor Chest | c 1D 11 | Triforce Chart 2 | can_access_secret_cave_entrance_on_private_oasis and Skull_Hammer | cave
* Private Oasis - Big Octo | o 21 | Orange Rupee | can_defeat_big_octos and Grappling_Hook | sea
* Private Oasis - Sunken Treasure | w 21 | Silver Rupee | Grappling_Hook and Treasure_Chart_1 | sunken

@ Spectacle Island
* Spectacle Island - Barrel Shooting - First Prize | x Barrel Shooting - First Prize | Piece of Heart |  | prize
* Spectacle Island - Barrel Shooting - Second Prize | x Barrel Shooting - Second Prize | Treasure Chart 17 |  | prize
* Spectacle Island - Sunken Treasure | w A | Silver Rupee | Grappling_Hook and Treasure_Chart_22 | sunken

@ Needle Rock Isle
* Needle Rock Isle - Chest | s 1D 3 | Piece of Heart | Bait_Bag
* Needle Rock Isle - Cave | c 1E 9 | Orange Rupee | fire_arrows | cave
* Needle Rock Isle - Golden Gunboat | o 1D | Triforce Chart 5 | Bombs and Grappling_Hook | sea
* Needle Rock Isle - Sunken Treasure | w 1D | Silver Rupee | Grappling_Hook and Treasure_Chart_28 | sunken

@ Angular Isles
* Angular Isles - Peak | s 2F 0 | Piece of Heart | 
* Angular Isles - Cave | c 1F 6 | Silver Rupee | can_access_secret_cave_entrance_on_angular_isles and Shield(2) and (can_fly_with_deku_leaf_indoors or Hookshot) | cave
* Angular Isles - Sunken Treasure | w 2F | Piece of Heart | Grappling_Hook and Treasure_Chart_15 | sunken

@ Boating Course
* Boating Course - Raft | s 30 15 | Boko Baba Seed |  | sea
* Boating Course - Cave | c 20 F | Submarine Chart | can_access_secret_cave_entrance_on_boating_course and can_hit_diamond_switches_at_range and can_defeat_miniblins_easily | cave
* Boating Course - Sunken Treasure | w 30 | Sea Hearts Chart | Grappling_Hook and Treasure_Chart_32 | sunken

@ Stone Watcher Island
* Stone Watcher Island - Cave | c 21 A | Triforce Chart 7 | Power_Bracelets and can_defeat_armos and can_defeat_wizzrobes and can_defeat_darknuts | cave
* Stone Watcher Island - Lookout Platform Chest | s 1F 12 | Red Rupee |  | sea
* Stone Watcher Island - Lookout Platform - Destroy the Cannons | s 1F 14 | Piece of Heart | can_destroy_cannons | sea
* Stone Watcher Island - Sunken Treasure | w 1F | Triforce Shard 3 | Grappling_Hook and chart_for_island_31 | shard

@ Islet of Steel
* Islet of Steel - Interior | c 22 4 | Triforce Chart 1 | Bombs
* Islet of Steel - Lookout Platform - Defeat the Enemies | s 1E 10 | Skull Necklace | Bow | sea
* Islet of Steel - Sunken Treasure | w 1E | Silver Rupee | Grappling_Hook and Treasure_Chart_35 | sunken

@ Overlook Island
* Overlook Island - Cave | c 23 B | Triforce Chart 8 | Hookshot and can_defeat_stalfos and can_defeat_wizzrobes and can_defeat_red_chuchus and can_defeat_keese and can_defeat_morths and can_defeat_kargarocs and can_defeat_darknuts | cave
* Overlook Island - Sunken Treasure | w 7 | Secret Cave Chart | Grappling_Hook and Treasure_Chart_13 | sunken

@ Bird's Peak Rock
* Bird's Peak Rock - Cave | c 24 10 | Triforce Chart 3 | Bait_Bag | cave
* Bird's Peak Rock - Sunken Treasure | w 23 | Silver Rupee | Grappling_Hook and Treasure_Chart_36 | sunken

@ Pawprint Isle
* Pawprint Isle - Chuchu Cave - Chest | c 25 1A | Piece of Heart |  | cave
* Pawprint Isle - Chuchu Cave - Behind Left Boulder | c 25 18 | Purple Rupee | can_move_boulders | cave
* Pawprint Isle - Chuchu Cave - Behind Right Boulder | c 25 19 | Joy Pendant | can_move_boulders | cave
* Pawprint Isle - Chuchu Cave - Scale the Wall | c 25 2 | Red Rupee | Grappling_Hook | cave
* Pawprint Isle - Wizzrobe Cave | c 26 2 | Silver Rupee | Hookshot and Bow and can_defeat_keese and can_defeat_magtails and can_defeat_red_chuchus and can_defeat_yellow_chuchus and can_defeat_red_bubbles and can_remove_peahat_armor | cave
* Pawprint Isle - Lookout Platform - Defeat the Enemies | s C 5 | Red Rupee |  | sea
* Pawprint Isle - Sunken Treasure | w C | Piece of Heart | Grappling_Hook and Treasure_Chart_30 | sunken

@ Thorned Fairy Island
* Thorned Fairy Island - Great Fairy | x Thorned Fairy Island - Great Fairy | Quiver | Skull_Hammer | fairy
* Thorned Fairy Island - Northeastern Lookout Platform - Destroy the Cannons | s 1C E | Golden Feather | can_destroy_cannons | sea
* Thorned Fairy Island - Southwestern Lookout Platform - Defeat the Enemies | s 1C F | Boko Baba Seed | can_fly_with_deku_leaf_outdoors | sea
* Thorned Fairy Island - Sunken Treasure | w 1C | Piece of Heart | Grappling_Hook and Treasure_Chart_5 | sunken

@ Eastern Fairy Island
* Eastern Fairy Island - Great Fairy | x Eastern Fairy Island - Great Fairy | Bomb Bag | can_move_boulders | fairy
* Eastern Fairy Island - Lookout Platform - Defeat the Cannons and Enemies | s 13 A | Boko Baba Seed | can_destroy_cannons | sea
* Eastern Fairy Island - Sunken Treasure | w 13 | Silver Rupee | Grappling_Hook and Treasure_Chart_3 | sunken

@ Western Fairy Island
* Western Fairy Island - Great Fairy | x Western Fairy Island - Great Fairy | Quiver | Skull_Hammer | fairy
* Western Fairy Island - Lookout Platform | s F 6 | Skull Necklace |  | sea
* Western Fairy Island - Sunken Treasure | w F | Silver Rupee | Grappling_Hook and Treasure_Chart_8 | sunken

@ Southern Fairy Island
* Southern Fairy Island - Great Fairy | x Southern Fairy Island - Great Fairy | Bomb Bag | can_access_fairy_fountain_entrance_on_southern_fairy_island | fairy
* Southern Fairy Island - Lookout Platform - Destroy the Northwest Cannons | s 27 17 | Treasure Chart 40 | can_destroy_cannons and can_fly_with_deku_leaf_outdoors | sea
* Southern Fairy Island - Lookout Platform - Destroy the Southeast Cannons | s 27 11 | Skull Necklace | can_destroy_cannons and can_fly_with_deku_leaf_outdoors | sea
* Southern Fairy Island - Sunken Treasure | w 27 | Piece of Heart | Grappling_Hook and Treasure_Chart_4 | sunken

@ Northern Fairy Island
* Northern Fairy Island - Great Fairy | x Northern Fairy Island - Great Fairy | Wallet |  | fairy
* Northern Fairy Island - Submarine | c 14 6 | Treasure Chart 22 |  | sea
* Northern Fairy Island - Sunken Treasure | w 3 | Silver Rupee | Grappling_Hook and Treasure_Chart_24 | sunken

@ Tingle Island
* Tingle Island - Ankle - Reward for All Tingle Statues | x Ankle - Reward for All Tingle Statues | 500 Rupees | Dragon_Tingle_Statue and Forbidden_Tingle_Statue and Goddess_Tingle_Statue and Earth_Tingle_Statue and Wind_Tingle_Statue
* Tingle Island - Big Octo | o 11 | Piece of Heart | can_defeat_12_eye_big_octos and Grappling_Hook | sea
* Tingle Island - Sunken Treasure | w 11 | Silver Rupee | Grappling_Hook and Treasure_Chart_10 | sunken

@ Diamond Steppe Island
* Diamond Steppe Island - Warp Maze Cave - First Chest | c 27 17 | Joy Pendant | Hookshot | cave
* Diamond Steppe Island - Warp Maze Cave - Second Chest | c 27 3 | Ghost Ship Chart | Hookshot | cave
* Diamond Steppe Island - Big Octo | o 24 | Orange Rupee | can_defeat_big_octos and Grappling_Hook | sea
* Diamond Steppe Island - Sunken Treasure | w 24 | Piece of Heart | Grappling_Hook and Treasure_Chart_23 | sunken

@ Bomb Island
* Bomb Island - Cave | c 28 5 | Piece of Heart | can_move_boulders and can_stun_magtails | cave
* Bomb Island - Lookout Platform - Defeat the Enemies | s 22 3 | Red Rupee |  | sea
* Bomb Island - Submarine | c 14 2 | Bottle |  | sea
* Bomb Island - Sunken Treasure | w 22 | Piece of Heart | Grappling_Hook and Treasure_Chart_20 | sunken

@ Rock Spire Isle
* Rock Spire Isle - Cave | c 29 8 | Treasure Chart 37 | Bombs | cave
* Rock Spire Isle - Beedle's Special Shop Ship - 500 Rupee Item | x Beedle's Special Shop Ship - 500 Rupee Item | Bottle | Wallet | shop
* Rock Spire Isle - Beedle's Special Shop Ship - 950 Rupee Item | x Beedle's Special Shop Ship - 950 Rupee Item | Piece of Heart | Wallet | shop
* Rock Spire Isle - Beedle's Special Shop Ship - 900 Rupee Item | x Beedle's Special Shop Ship - 900 Rupee Item | Treasure Chart 4 | Wallet | shop
* Rock Spire Isle - Western Lookout Platform - Destroy the Cannons | s 10 17 | Orange Rupee | can_destroy_cannons and can_fly_with_deku_leaf_outdoors | sea
* Rock Spire Isle - Eastern Lookout Platform - Destroy the Cannons | s 10 18 | Golden Feather | can_destroy_cannons and can_fly_with_deku_leaf_outdoors | sea
* Rock Spire Isle - Center Lookout Platform | s 10 19 | Red Rupee |  | sea
* Rock Spire Isle - Southeast Gunboat | o 10 | Piece of Heart | Bombs and Grappling_Hook | sea
* Rock Spire Isle - Sunken Treasure | w 10 | Piece of Heart | Grappling_Hook and Treasure_Chart_2 | sunken

@ Shark Island
* Shark Island - Cave | c 2A 16 | Silver Rupee | can_access_secret_cave_entrance_on_shark_island and can_defeat_miniblins | cave
* Shark Island - Sunken Treasure | w 26 | Silver Rupee | Grappling_Hook and Treasure_Chart_16 | sunken

@ Cliff Plateau Isles
* Cliff Plateau Isles - Cave | c 2B 7 | Joy Pendant | can_defeat_boko_babas | cave
* Cliff Plateau Isles - Highest Isle | s 2A 1 | Treasure Chart 25 | can_access_inner_entrance_in_cliff_plateau_isles_secret_cave | cave
* Cliff Plateau Isles - Lookout Platform | s 2A 13 | Boko Baba Seed |  | sea
* Cliff Plateau Isles - Sunken Treasure | w 2A | Triforce Shard 5 | Grappling_Hook and chart_for_island_42 | shard

@ Crescent Moon Island
* Crescent Moon Island - Chest | s 5 4 | Treasure Chart 10 | 
* Crescent Moon Island - Submarine | c 14 7 | Treasure Chart 9 | can_defeat_miniblins | sea
* Crescent Moon Island - Sunken Treasure | w 5 | Piece of Heart | Grappling_Hook and Treasure_Chart_11 | sunken

@ Horseshoe Island
* Horseshoe Island - Play Golf | s 2B 5 | Treasure Chart 28 | Deku_Leaf and (can_fly_with_deku_leaf_outdoors or Hookshot)
* Horseshoe Island - Cave | c 2C 1 | Treasure Chart 8 | Deku_Leaf and can_defeat_mothulas and can_defeat_winged_mothulas | cave
* Horseshoe Island - Northwestern Lookout Platform | s 2B 1A | Skull Necklace |  | sea
* Horseshoe Island - Southeastern Lookout Platform | s 2B 1B | Golden Feather |  | sea
* Horseshoe Island - Sunken Treasure | w 2B | Silver Rupee | Grappling_Hook and Treasure_Chart_9 | sunken

@ Flight Control Platform
* Flight Control Platform - Bird-Man Contest - First Prize | x Bird-Man Contest - First Prize | Piece of Heart | can_fly_with_deku_leaf_outdoors and Magic_Meter(2) | prize
* Flight Control Platform - Submarine | c 14 3 | Platform Chart | can_defeat_wizzrobes and can_defeat_red_chuchus and can_defeat_miniblins and Bow | sea
* Flight Control Platform - Sunken Treasure | w E | Island Hearts Chart | Grappling_Hook and Treasure_Chart_19 | sunken

@ Star Island
* Star Island - Cave | c 2D 6 | Piece of Heart | can_move_boulders and can_defeat_magtails | cave
* Star Island - Lookout Platform | s 2 4 | Golden Feather |  | sea
* Star Island - Sunken Treasure | w 2 | Silver Rupee | Grappling_Hook and Treasure_Chart_7 | sunken

@ Star Belt Archipelago
* Star Belt Archipelago - Lookout Platform | s 15 B | Red Rupee |  | sea
* Star Belt Archipelago - Sunken Treasure | w 15 | Silver Rupee | Grappling_Hook and Treasure_Chart_27 | sunken

@ Five-Star Isles
* Five-Star Isles - Lookout Platform - Destroy the Cannons | s 31 2 47 | Golden Feather | can_destroy_cannons | sea
* Five-Star Isles - Raft | s 31 2 4 | Red Rupee |  | sea
* Five-Star Isles - Submarine | c 14 1 | Piece of Heart |  | sea
* Five-Star Isles - Sunken Treasure | w 31 | Piece of Heart | Grappling_Hook and Treasure_Chart_33 | sunken

@ Seven-Star Isles
* Seven-Star Isles - Center Lookout Platform | s 6 8 | Red Rupee |  | sea
* Seven-Star Isles - Northern Lookout Platform | s 6 7 | Golden Feather |  | sea
* Seven-Star Isles - Southern Lookout Platform | s 6 16 | Treasure Chart 16 | Bow | sea
* Seven-Star Isles - Big Octo | o 6 | Piece of Heart | can_defeat_12_eye_big_octos and Grappling_Hook | sea
* Seven-Star Isles - Sunken Treasure | w 6 | Triforce Shard 7 | Grappling_Hook and chart_for_island_6 and Bombs | shard

@ Cyclops Reef
* Cyclops Reef - Destroy the Cannons and Gunboats | s 18 B | Treasure Chart 21 | Bombs and can_fly_with_deku_leaf_outdoors | sea
* Cyclops Reef - Lookout Platform - Defeat the Enemies | s 18 C | Golden Feather |  | sea
* Cyclops Reef - Sunken Treasure | w 18 | Light Ring Chart | Grappling_Hook and Treasure_Chart_21 and Bombs | sunken

@ Two-Eye Reef
* Two-Eye Reef - Destroy the Cannons and Gunboats | s 2E D | Treasure Chart 13 | Bombs and can_fly_with_deku_leaf_outdoors | sea
* Two-Eye Reef - Lookout Platform | s 2E 15 | Purple Rupee |  | sea
* Two-Eye Reef - Big Octo Great Fairy | x Big Octo Great Fairy | Magic Meter | can_defeat_big_octos | sea fairy
* Two-Eye Reef - Sunken Treasure | w 2E | Triforce Shard 8 | Grappling_Hook and chart_for_island_46 and Bombs | shard

@ Three-Eye Reef
* Three-Eye Reef - Destroy the Cannons and Gunboats | s 16 C | Treasure Chart 32 | Bombs and can_fly_with_deku_leaf_outdoors | sea
* Three-Eye Reef - Sunken Treasure | w 16 | Piece of Heart | Grappling_Hook and Treasure_Chart_38 and Bombs | sunken

@ Four-Eye Reef
* Four-Eye Reef - Destroy the Cannons and Gunboats | s 8 E | Treasure Chart 19 | Bombs and can_fly_with_deku_leaf_outdoors | sea
* Four-Eye Reef - Sunken Treasure | w 8 | Great Fairy Chart | Grappling_Hook and Treasure_Chart_41 and Bombs | sunken

@ Five-Eye Reef
* Five-Eye Reef - Destroy the Cannons | s 25 F | Treasure Chart 41 | can_destroy_cannons and can_fly_with_deku_leaf_outdoors | sea
* Five-Eye Reef - Lookout Platform | s 25 14 | Golden Feather |  | sea
* Five-Eye Reef - Sunken Treasure | w 25 | Silver Rupee | Grappling_Hook and Treasure_Chart_12 and can_destroy_cannons | sunken

@ Six-Eye Reef
* Six-Eye Reef - Destroy the Cannons and Gunboats | s 19 11 | Treasure Chart 26 | Bombs and can_fly_with_deku_leaf_outdoors | sea
* Six-Eye Reef - Lookout Platform - Destroy the Cannons | s 19 D | Skull Necklace | can_destroy_cannons | sea
* Six-Eye Reef - Submarine | c 14 0 | Piece of Heart |  | sea
* Six-Eye Reef - Sunken Treasure | w 19 | Silver Rupee | Grappling_Hook and Treasure_Chart_6 and Bombs | sunken

@ Forsaken Fortress Sector
* Forsaken Fortress Sector - Sunken Treasure | w 1 | Silver Rupee | Grappling_Hook and Treasure_Chart_25 | sunken

@ Gale Isle
* Gale Isle - Sunken Treasure | w 4 | Triforce Shard 2 | Grappling_Hook and chart_for_island_4 | shard

@ Northern Triangle Island
* Northern Triangle Island - Sunken Treasure | w 12 | Octo Chart | Grappling_Hook and Treasure_Chart_26 | sunken

@ Tower of the Gods Sector
* Tower of the Gods Sector - Sunken Treasure | w 1A | Silver Rupee | Grappling_Hook and Treasure_Chart_14 | sunken

@ Eastern Triangle Island
* Eastern Triangle Island - Sunken Treasure | w 1B | Silver Rupee | Grappling_Hook and Treasure_Chart_34 | sunken

@ Southern Triangle Island
* Southern Triangle Island - Sunken Treasure | w 20 | Triforce Shard 6 | Grappling_Hook and chart_for_island_32 and can_defeat_seahats | shard
"""
