#pragma once

#include <string_view>

namespace sly3::debugprops
{
// Exact groups for the reduced, isolated preview worlds. Never request a
// level group, a similarly named mission or all of a world's scenery.
inline bool extraPropGroup(int world, std::string_view group)
{
    switch (world) {
    case 3:
        return group == "FK$Xv_sign_sandwichboard"
            || group == "FK$Xv_cart_vending"
            || group == "FK$Xv_chimney_pipe"
            || group == "FK$Xv_potted_plant"
            || group == "FK$Xantenna"
            || group == "FK$Xv_door_apt"
            || group == "FK$Xv_divan"
            || group == "FK$Xv_canal_boat_police_art"
            || group == "FK$Xv_chopper_carmelita"
            || group == "FK$Xv_tar_valve"
            || group == "FK$Xkeypad"
            || group == "FK$Xv_door_apt_fancy"
            || group == "FK$Xv_door_apt_double"
            || group == "FK$Xv_coffee_roaster"
            || group == "FK$Xv_tree"
            || group == "FK$Xv_chimney_round"
            || group == "FK$Xv_door_opera"
            || group == "FK$Xv_hide_table"
            || group == "FK$Xv_steering_wheel"
            || group == "FK$Xv_skylight_murray"
            || group == "FK$Xv_door_cellar"
            || group == "FK$Xv_chimney_long";
    case 5:
        return group == "FK$Xv_coffee_display"
            || group == "FK$Xv_coffee_station"
            || group == "FK$Xtable_tablecloth"
            || group == "FK$Xv_blueprint";
    case 6:
        return group == "FK$Xv_tar_pipe"
            || group == "FK$Xv_fountain_cupid"
            || group == "FK$Xv_door_iron_bar";
    case 7:
        return group == "FK$Xv_cop_desk";
    case 8:
        return group == "FK$Xo_bottle"
            || group == "FK$Xo_fence_metal"
            || group == "FK$Xo_fragile_bottle"
            || group == "FK$Xo_windmill"
            || group == "FK$Xo_drill_cart"
            || group == "FK$Xclimb_tree"
            || group == "FK$Xo_minecart_hide"
            || group == "FK$Xo_door_bar"
            || group == "FK$Xo_oil_drum"
            || group == "FK$Xo_door_cave"
            || group == "FK$Xo_chimney"
            || group == "FK$Xo_log_bench"
            || group == "FK$Xo_truck_broken"
            || group == "FK$Xo_chimeny_factory";
    case 15:
        return group == "FK$Xcrate_small"
            || group == "FK$Xh_tool_chest"
            || group == "FK$Xh_mug"
            || group == "FK$Xh_lamp_post"
            || group == "FK$Xbarrel"
            || group == "FK$Xh_bench"
            || group == "FK$Xtable_cafe"
            || group == "FK$Xchair"
            || group == "FK$Xh_potted_plant"
            || group == "FK$Xh_wood_bundle"
            || group == "FK$Xh_couch"
            || group == "FK$Xh_scarecrow"
            || group == "FK$Xh_hangar_doors"
            || group == "FK$Xh_door_room_int"
            || group == "FK$Xh_door_hotel"
            || group == "FK$Xh_blimp_terminal"
            || group == "FK$Xh_manhole_cover"
            || group == "FK$Xh_tree"
            || group == "FK$Xh_crawl_heystack";
    case 16:
        return group == "FK$Xh_can_column"
            || group == "FK$Xh_bar_stool"
            || group == "FK$Xh_table_lobby"
            || group == "FK$Xh_chair_hotel"
            || group == "FK$Xh_luggage_cart"
            || group == "FK$Xh_house_of_cards"
            || group == "FK$Xh_dresser"
            || group == "FK$Xh_tv";
    case 23:
        return group == "FK$Xthrow_rock"
            || group == "FK$Xc_fb_vase"
            || group == "FK$Xc_lamp_post"
            || group == "FK$Xc_climb_banner_pole"
            || group == "FK$Xc_powder_keg_cart"
            || group == "FK$Xc_boat"
            || group == "FK$Xc_grave_headstone"
            || group == "FK$Xc_fence_wood"
            || group == "FK$Xc_statue_dragon"
            || group == "FK$Xc_door_mountain"
            || group == "FK$Xc_crawl_tree"
            || group == "FK$Xc_door_double"
            || group == "FK$Xc_door_double_palace"
            || group == "FK$Xc_grave_crypt"
            || group == "FK$Xc_fireworks_bundle"
            || group == "FK$Xc_van_suv"
            || group == "FK$Xc_bamboo_tree_high_res"
            || group == "FK$Xc_rickshaw_hide"
            || group == "FK$Xc_bell"
            || group == "FK$Xc_powder_keg"
            || group == "FK$Xc_rccar_bump"
            || group == "FK$Xc_chest_freezer"
            || group == "FK$Xc_door_hatch"
            || group == "FK$Xc_grave_headstone_tall"
            || group == "FK$Xc_door_square"
            || group == "FK$Xc_fence_post"
            || group == "FK$Xc_rail_arch";
    case 24:
        return group == "FK$Xc_table_square"
            || group == "FK$Xc_chair_square"
            || group == "FK$Xc_pinwheel";
    case 28:
        return group == "FK$Xc_window_hall"
            || group == "FK$Xc_weaponsrack"
            || group == "FK$Xc_pig_statue_medium";
    case 29:
        return group == "FK$Xc_door_hall"
            || group == "FK$Xc_candle"
            || group == "FK$Xc_partition"
            || group == "FK$Xc_door_paper"
            || group == "FK$Xc_table_fancy"
            || group == "FK$Xc_baboon_statue"
            || group == "FK$Xc_dragon_head"
            || group == "FK$Xc_fence_hall_b";
    case 30:
        return group == "FK$Xc_incense_bowl"
            || group == "FK$Xc_security_vase";
    case 31:
        return group == "FK$Xp_pot"
            || group == "FK$Xp_stool"
            || group == "FK$Xp_pup_tent"
            || group == "FK$Xp_sign_danger"
            || group == "FK$Xp_keg_rack"
            || group == "FK$Xp_table_planks"
            || group == "FK$Xp_palm_tree_climbable"
            || group == "FK$Xp_dive_collectible_cannon"
            || group == "FK$Xp_chimney_boiler"
            || group == "FK$Xp_hide_table"
            || group == "FK$Xp_stone_fort"
            || group == "FK$Xp_boat_cannon"
            || group == "FK$Xp_stone_tooth"
            || group == "FK$Xp_boiler_control"
            || group == "FK$Xp_door_skull_back"
            || group == "FK$Xp_strong_box"
            || group == "FK$Xp_eye_patch"
            || group == "FK$Xp_pirate_hat";
    case 33:
        return group == "FK$Xp_treasure_chest";
    case 34:
        return group == "FK$Xp_torch_tiki";
    case 35:
        return group == "FK$Xm_fence_post"
            || group == "FK$Xm_track_switch"
            || group == "FK$Xm_pump_big"
            || group == "FK$Xm_rock_bit"
            || group == "FK$Xm_bush_whack";
    case 36:
        return group == "FK$Xm_sea_mushroom"
            || group == "FK$Xm_sea_star";
    case 38:
        return group == "FK$Xm_money_bag";
    default:
        return false;
    }
}
} // namespace sly3::debugprops
