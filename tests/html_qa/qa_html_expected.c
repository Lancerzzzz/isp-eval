/*
 * Frozen v0.6 HTML-report QA expectations for all 77 image + 45 trace
 * synthetic self-check cases.
 *
 * Frozen once from the v0.5 baseline reports at commit 83bd741 and the
 * generator expectation matrices; independent of the HTML presentation
 * layer under test. Do not regenerate from CLI/HTML output during tests.
 */
#include "qa_html_expected.h"

#include <stdio.h>
#include <string.h>

static const qa_html_case_expect k_cases[] = {
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_3dnr", "3dnr",
        "improved", "clean",
        "", "",
        "temporal_std", "Y code", "lower_is_better",
        "6.44957", "0", "-6.44957", 1,
        8u, 0u, 1u, 7u, 7u, 2u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_3dnr_ghost", "3dnr",
        "improved_with_cost", "cost",
        "", "",
        "temporal_std", "Y code", "lower_is_better",
        "6.44957", "0", "-6.44957", 1,
        8u, 0u, 1u, 7u, 7u, 2u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_3dnr_nochange", "3dnr",
        "no_significant_change", "clean",
        "", "",
        "temporal_std", "Y code", "lower_is_better",
        "6.44957", "6.44957", "0", 1,
        8u, 0u, 1u, 7u, 0u, 2u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_alsc", "alsc",
        "improved", "clean",
        "", "",
        "alsc_worst_corner_dev_pct", "%", "lower_is_better",
        "41.215", "0", "-41.215", 1,
        7u, 0u, 3u, 4u, 3u, 5u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_alsc_nochange", "alsc",
        "no_significant_change", "clean",
        "", "",
        "alsc_worst_corner_dev_pct", "%", "lower_is_better",
        "41.215", "41.215", "0", 1,
        7u, 0u, 3u, 4u, 0u, 5u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_alsc_overcorr", "alsc",
        "worse", "cost",
        "", "",
        "alsc_worst_corner_dev_pct", "%", "lower_is_better",
        "41.215", "46.2152", "5.00023", 1,
        7u, 0u, 3u, 4u, 3u, 5u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_alsc_overcorr_saturated", "alsc",
        "unverified", "unmeasured",
        "", "",
        "alsc_worst_corner_dev_pct", "%", "lower_is_better",
        "", "", "", 0,
        7u, 7u, 3u, 4u, 4u, 5u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_ccm", "ccm",
        "improved", "clean",
        "", "",
        "ccm_de00_median", "dE00", "lower_is_better",
        "9.22723", "0.522276", "-8.70495", 1,
        5u, 0u, 1u, 4u, 3u, 1u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_ccm_neutral_cast", "ccm",
        "improved_with_cost", "cost",
        "", "",
        "ccm_de00_median", "dE00", "lower_is_better",
        "9.22723", "0.589416", "-8.63781", 1,
        5u, 0u, 1u, 4u, 4u, 1u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_ccm_nochange", "ccm",
        "no_significant_change", "clean",
        "", "",
        "ccm_de00_median", "dE00", "lower_is_better",
        "9.22723", "9.22723", "0", 1,
        5u, 0u, 1u, 4u, 0u, 1u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_demosaic", "demosaic",
        "improved", "clean",
        "", "",
        "neutral_false_color", "code8", "lower_is_better",
        "21.6102", "0", "-21.6102", 1,
        6u, 1u, 2u, 4u, 1u, 2u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_demosaic_blur", "demosaic",
        "improved_with_cost", "cost",
        "", "",
        "neutral_false_color", "code8", "lower_is_better",
        "21.6102", "0", "-21.6102", 1,
        6u, 1u, 2u, 4u, 4u, 2u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_demosaic_nochange", "demosaic",
        "no_significant_change", "clean",
        "", "",
        "neutral_false_color", "code8", "lower_is_better",
        "21.6102", "21.6102", "0", 1,
        6u, 1u, 2u, 4u, 1u, 2u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_hdr", "hdr",
        "improved", "clean",
        "", "",
        "dark_local_contrast", "code", "higher_is_better",
        "0", "4.43571", "4.43571", 1,
        9u, 0u, 4u, 5u, 1u, 3u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_hdr_nochange", "hdr",
        "no_significant_change", "clean",
        "", "",
        "dark_local_contrast", "code", "higher_is_better",
        "0", "0", "0", 1,
        9u, 0u, 4u, 5u, 0u, 3u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_hdr_sidefx", "hdr",
        "improved_with_cost", "cost",
        "", "",
        "dark_local_contrast", "code", "higher_is_better",
        "0", "5.65307", "5.65307", 1,
        9u, 0u, 4u, 5u, 3u, 3u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_wdr", "wdr",
        "improved", "clean",
        "", "",
        "dark_local_contrast", "code", "higher_is_better",
        "0", "4.46429", "4.46429", 1,
        8u, 0u, 2u, 6u, 2u, 3u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_wdr_halo", "wdr",
        "improved_with_cost", "cost",
        "", "",
        "dark_local_contrast", "code", "higher_is_better",
        "0", "5.26071", "5.26071", 1,
        8u, 0u, 2u, 6u, 4u, 3u, 0u
    },
    {
        "legacy19", /* fixture_set */
        1, /* kind */
        "synthetic_wdr_nochange", "wdr",
        "no_significant_change", "clean",
        "", "",
        "dark_local_contrast", "code", "higher_is_better",
        "0", "0", "0", 1,
        8u, 0u, 2u, 6u, 0u, 3u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_chroma_nr", "chroma_nr",
        "improved", "clean",
        "", "",
        "primary_chroma_noise", "C code", "lower_is_better",
        "10.6867", "0.847699", "-9.83904", 1,
        8u, 0u, 1u, 7u, 2u, 2u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_chroma_nr_nochange", "chroma_nr",
        "no_significant_change", "clean",
        "", "",
        "primary_chroma_noise", "C code", "lower_is_better",
        "10.6867", "10.6867", "0", 1,
        8u, 0u, 1u, 7u, 0u, 2u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_chroma_nr_sidefx", "chroma_nr",
        "improved_with_cost", "cost",
        "", "",
        "primary_chroma_noise", "C code", "lower_is_better",
        "10.6867", "0.847699", "-9.83904", 1,
        8u, 0u, 1u, 7u, 4u, 2u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_despike", "despike",
        "improved", "clean",
        "", "",
        "impulse_peak_residual", "Y code", "lower_is_better",
        "104", "0", "-104", 1,
        6u, 0u, 2u, 4u, 0u, 2u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_despike_nochange", "despike",
        "no_significant_change", "clean",
        "", "",
        "impulse_peak_residual", "Y code", "lower_is_better",
        "104", "104", "0", 1,
        6u, 0u, 2u, 4u, 0u, 2u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_despike_sidefx", "despike",
        "improved_with_cost", "cost",
        "", "",
        "impulse_peak_residual", "Y code", "lower_is_better",
        "104", "0", "-104", 1,
        6u, 0u, 2u, 4u, 2u, 2u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_dpc", "dpc",
        "improved", "clean",
        "", "",
        "bright_point_residual", "Y code", "lower_is_better",
        "101.5", "0", "-101.5", 1,
        7u, 0u, 3u, 4u, 0u, 2u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_dpc_nochange", "dpc",
        "no_significant_change", "clean",
        "", "",
        "bright_point_residual", "Y code", "lower_is_better",
        "101.5", "101.5", "0", 1,
        7u, 0u, 3u, 4u, 0u, 2u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_dpc_sidefx", "dpc",
        "improved_with_cost", "cost",
        "", "",
        "bright_point_residual", "Y code", "lower_is_better",
        "101.5", "0", "-101.5", 1,
        7u, 0u, 3u, 4u, 2u, 2u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_luma_nr", "luma_nr",
        "improved", "clean",
        "", "",
        "primary_detrended_noise", "Y code", "lower_is_better",
        "9.49602", "1.41356", "-8.08246", 1,
        5u, 0u, 1u, 4u, 2u, 2u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_luma_nr_nochange", "luma_nr",
        "no_significant_change", "clean",
        "", "",
        "primary_detrended_noise", "Y code", "lower_is_better",
        "9.49602", "9.49602", "0", 1,
        5u, 0u, 1u, 4u, 0u, 2u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_luma_nr_sidefx", "luma_nr",
        "improved_with_cost", "cost",
        "", "",
        "primary_detrended_noise", "Y code", "lower_is_better",
        "9.49602", "1.41356", "-8.08246", 1,
        5u, 0u, 1u, 4u, 3u, 2u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_sharpness", "sharpness",
        "improved", "clean",
        "", "",
        "edge_width_10_90", "px", "lower_is_better",
        "6.4", "0.8", "-5.6", 1,
        6u, 0u, 1u, 5u, 0u, 2u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_sharpness_nochange", "sharpness",
        "no_significant_change", "clean",
        "", "",
        "edge_width_10_90", "px", "lower_is_better",
        "6.4", "6.4", "0", 1,
        6u, 0u, 1u, 5u, 0u, 2u, 0u
    },
    {
        "detail15", /* fixture_set */
        1, /* kind */
        "synthetic_sharpness_sidefx", "sharpness",
        "improved_with_cost", "cost",
        "", "",
        "edge_width_10_90", "px", "lower_is_better",
        "6.4", "0.605405", "-5.79459", 1,
        6u, 0u, 1u, 5u, 2u, 2u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_crosstalk", "crosstalk",
        "improved", "clean",
        "", "",
        "primary_maze_alternation", "Y code", "lower_is_better",
        "13.4951", "0", "-13.4951", 1,
        8u, 0u, 1u, 7u, 2u, 2u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_crosstalk_nochange", "crosstalk",
        "no_significant_change", "clean",
        "", "",
        "primary_maze_alternation", "Y code", "lower_is_better",
        "13.4951", "13.4951", "0", 1,
        8u, 0u, 1u, 7u, 0u, 2u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_crosstalk_sidefx", "crosstalk",
        "improved_with_cost", "cost",
        "", "",
        "primary_maze_alternation", "Y code", "lower_is_better",
        "13.4951", "0", "-13.4951", 1,
        8u, 0u, 1u, 7u, 3u, 2u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_false_color", "false_color",
        "improved", "clean",
        "", "",
        "primary_false_color", "C code", "lower_is_better",
        "22.6274", "0", "-22.6274", 1,
        9u, 0u, 1u, 8u, 0u, 2u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_false_color_nochange", "false_color",
        "no_significant_change", "clean",
        "", "",
        "primary_false_color", "C code", "lower_is_better",
        "22.6274", "22.6274", "0", 1,
        9u, 0u, 1u, 8u, 0u, 2u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_false_color_sidefx", "false_color",
        "improved_with_cost", "cost",
        "", "",
        "primary_false_color", "C code", "lower_is_better",
        "22.6274", "0", "-22.6274", 1,
        9u, 0u, 1u, 8u, 2u, 2u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_lsc", "lsc",
        "improved", "clean",
        "", "",
        "lsc_worst_corner_dev_pct", "%", "lower_is_better",
        "30.1282", "0", "-30.1282", 1,
        7u, 0u, 3u, 4u, 0u, 5u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_lsc_nochange", "lsc",
        "no_significant_change", "clean",
        "", "",
        "lsc_worst_corner_dev_pct", "%", "lower_is_better",
        "30.1282", "30.1282", "0", 1,
        7u, 0u, 3u, 4u, 0u, 5u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_lsc_sidefx", "lsc",
        "improved_with_cost", "cost",
        "", "",
        "lsc_worst_corner_dev_pct", "%", "lower_is_better",
        "30.1282", "0.0291026", "-30.0991", 1,
        7u, 0u, 3u, 4u, 1u, 5u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_obc", "obc",
        "improved", "clean",
        "", "",
        "obc_black_bias_code", "Y code", "lower_is_better",
        "24", "2", "-22", 1,
        7u, 0u, 1u, 6u, 1u, 2u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_obc_crushed", "obc",
        "worse", "cost",
        "", "",
        "obc_black_bias_code", "Y code", "lower_is_better",
        "24", "2", "-22", 1,
        7u, 0u, 1u, 6u, 4u, 2u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_obc_nochange", "obc",
        "no_significant_change", "clean",
        "", "",
        "obc_black_bias_code", "Y code", "lower_is_better",
        "24", "24", "0", 1,
        7u, 0u, 1u, 6u, 0u, 2u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_obc_sidefx", "obc",
        "improved_with_cost", "cost",
        "", "",
        "obc_black_bias_code", "Y code", "lower_is_better",
        "24", "2", "-22", 1,
        7u, 0u, 1u, 6u, 3u, 2u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_pfc", "pfc",
        "improved", "clean",
        "", "",
        "primary_purple_fringe", "C code", "lower_is_better",
        "29", "0", "-29", 1,
        9u, 0u, 1u, 8u, 0u, 2u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_pfc_nochange", "pfc",
        "no_significant_change", "clean",
        "", "",
        "primary_purple_fringe", "C code", "lower_is_better",
        "29", "29", "0", 1,
        9u, 0u, 1u, 8u, 0u, 2u, 0u
    },
    {
        "optics16", /* fixture_set */
        1, /* kind */
        "synthetic_pfc_sidefx", "pfc",
        "improved_with_cost", "cost",
        "", "",
        "primary_purple_fringe", "C code", "lower_is_better",
        "29", "0", "-29", 1,
        9u, 0u, 1u, 8u, 1u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_adaptive_gamma", "adaptive_gamma",
        "improved", "clean",
        "", "",
        "adaptive_gamma_target_rel_error", "ratio", "lower_is_better",
        "0.557728", "0", "-0.557728", 1,
        8u, 0u, 1u, 7u, 4u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_adaptive_gamma_nochange", "adaptive_gamma",
        "no_significant_change", "clean",
        "", "",
        "adaptive_gamma_target_rel_error", "ratio", "lower_is_better",
        "0.557728", "0.557728", "0", 1,
        8u, 0u, 1u, 7u, 0u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_adaptive_gamma_sidefx", "adaptive_gamma",
        "improved_with_cost", "cost",
        "", "",
        "adaptive_gamma_target_rel_error", "ratio", "lower_is_better",
        "0.557728", "0", "-0.557728", 1,
        8u, 0u, 1u, 7u, 5u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_color_to_gray", "color_to_gray",
        "improved", "clean",
        "", "",
        "target_gray_error", "code8", "lower_is_better",
        "34.9444", "0", "-34.9444", 1,
        11u, 0u, 1u, 10u, 3u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_color_to_gray_nochange", "color_to_gray",
        "no_significant_change", "clean",
        "", "",
        "target_gray_error", "code8", "lower_is_better",
        "34.9444", "34.9444", "0", 1,
        11u, 0u, 1u, 10u, 0u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_color_to_gray_sidefx", "color_to_gray",
        "improved_with_cost", "cost",
        "", "",
        "target_gray_error", "code8", "lower_is_better",
        "34.9444", "0", "-34.9444", 1,
        11u, 0u, 1u, 10u, 8u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_color_transform", "color_transform",
        "improved", "clean",
        "", "",
        "target_rgb_error", "code8", "lower_is_better",
        "51.2083", "0", "-51.2083", 1,
        13u, 0u, 1u, 12u, 3u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_color_transform_nochange", "color_transform",
        "no_significant_change", "clean",
        "", "",
        "target_rgb_error", "code8", "lower_is_better",
        "51.2083", "51.2083", "0", 1,
        13u, 0u, 1u, 12u, 0u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_color_transform_sidefx", "color_transform",
        "improved_with_cost", "cost",
        "", "",
        "target_rgb_error", "code8", "lower_is_better",
        "51.2083", "0", "-51.2083", 1,
        13u, 0u, 1u, 12u, 9u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_contrast_brightness", "contrast_brightness",
        "improved", "clean",
        "", "",
        "cb_tone_mapping_mae", "Y code", "lower_is_better",
        "57.125", "0", "-57.125", 1,
        8u, 0u, 3u, 5u, 0u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_contrast_brightness_nochange", "contrast_brightness",
        "no_significant_change", "clean",
        "", "",
        "cb_tone_mapping_mae", "Y code", "lower_is_better",
        "57.125", "57.125", "0", 1,
        8u, 0u, 3u, 5u, 0u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_contrast_brightness_sidefx", "contrast_brightness",
        "improved_with_cost", "cost",
        "", "",
        "cb_tone_mapping_mae", "Y code", "lower_is_better",
        "57.125", "0", "-57.125", 1,
        8u, 0u, 3u, 5u, 3u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_dehaze", "dehaze",
        "improved", "clean",
        "", "",
        "dehaze_region_luma_mae", "code8", "lower_is_better",
        "35.6541", "0", "-35.6541", 1,
        8u, 0u, 3u, 5u, 0u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_dehaze_nochange", "dehaze",
        "no_significant_change", "clean",
        "", "",
        "dehaze_region_luma_mae", "code8", "lower_is_better",
        "35.6541", "35.6541", "0", 1,
        8u, 0u, 3u, 5u, 0u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_dehaze_sidefx", "dehaze",
        "improved_with_cost", "cost",
        "", "",
        "dehaze_region_luma_mae", "code8", "lower_is_better",
        "35.6541", "0", "-35.6541", 1,
        8u, 0u, 3u, 5u, 4u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_gamma", "gamma",
        "improved", "clean",
        "", "",
        "gamma_gray_curve_mae", "Y code", "lower_is_better",
        "81.25", "0", "-81.25", 1,
        11u, 0u, 5u, 6u, 0u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_gamma_nochange", "gamma",
        "no_significant_change", "clean",
        "", "",
        "gamma_gray_curve_mae", "Y code", "lower_is_better",
        "81.25", "81.25", "0", 1,
        11u, 0u, 5u, 6u, 0u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_gamma_sidefx", "gamma",
        "improved_with_cost", "cost",
        "", "",
        "gamma_gray_curve_mae", "Y code", "lower_is_better",
        "81.25", "0", "-81.25", 1,
        11u, 0u, 5u, 6u, 3u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_hsv", "hsv",
        "improved", "clean",
        "", "",
        "hsv_distance_mean", "distance", "lower_is_better",
        "0.0714839", "0", "-0.0714839", 1,
        10u, 0u, 1u, 9u, 4u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_hsv_nochange", "hsv",
        "no_significant_change", "clean",
        "", "",
        "hsv_distance_mean", "distance", "lower_is_better",
        "0.0714839", "0.0714839", "0", 1,
        10u, 0u, 1u, 9u, 0u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_hsv_sidefx", "hsv",
        "improved_with_cost", "cost",
        "", "",
        "hsv_distance_mean", "distance", "lower_is_better",
        "0.0714839", "0", "-0.0714839", 1,
        10u, 0u, 1u, 9u, 7u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_saturation", "saturation",
        "improved", "clean",
        "", "",
        "sat_chroma_error_mean", "fraction", "lower_is_better",
        "0.197794", "0", "-0.197794", 1,
        10u, 0u, 1u, 9u, 4u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_saturation_nochange", "saturation",
        "no_significant_change", "clean",
        "", "",
        "sat_chroma_error_mean", "fraction", "lower_is_better",
        "0.197794", "0.197794", "0", 1,
        10u, 0u, 1u, 9u, 0u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_saturation_sidefx", "saturation",
        "improved_with_cost", "cost",
        "", "",
        "sat_chroma_error_mean", "fraction", "lower_is_better",
        "0.197794", "0", "-0.197794", 1,
        10u, 0u, 1u, 9u, 7u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_temperature_compensation", "temperature_compensation",
        "improved", "clean",
        "", "",
        "temperature_target_rgb_error", "RGB code", "lower_is_better",
        "15.5729", "0", "-15.5729", 1,
        8u, 0u, 2u, 6u, 0u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_temperature_compensation_nochange", "temperature_compensation",
        "no_significant_change", "clean",
        "", "",
        "temperature_target_rgb_error", "RGB code", "lower_is_better",
        "15.5729", "15.5729", "0", 1,
        8u, 0u, 2u, 6u, 0u, 2u, 0u
    },
    {
        "render27", /* fixture_set */
        1, /* kind */
        "synthetic_temperature_compensation_sidefx", "temperature_compensation",
        "improved_with_cost", "cost",
        "", "",
        "temperature_target_rgb_error", "RGB code", "lower_is_better",
        "15.5729", "0", "-15.5729", 1,
        8u, 0u, 2u, 6u, 5u, 2u, 0u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_ae_control", "ae_control",
        "improved", "clean",
        "valid", "unverified",
        "ae_settle_time_ms", "ms", "lower_is_better",
        "540", "40", "-500", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_ae_control_nochange", "ae_control",
        "no_significant_change", "clean",
        "valid", "unverified",
        "ae_settle_time_ms", "ms", "lower_is_better",
        "540", "540", "0", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_ae_control_sidefx", "ae_control",
        "improved", "cost",
        "valid", "unverified",
        "ae_settle_time_ms", "ms", "lower_is_better",
        "540", "0", "-540", 1,
        3u, 0u, 2u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_ae_flicker", "ae_flicker",
        "improved", "clean",
        "valid", "unverified",
        "flicker_band_amplitude", "%", "lower_is_better",
        "20", "0", "-20", 1,
        3u, 0u, 2u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_ae_flicker_nochange", "ae_flicker",
        "no_significant_change", "clean",
        "valid", "unverified",
        "flicker_band_amplitude", "%", "lower_is_better",
        "20", "20", "0", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_ae_flicker_sidefx", "ae_flicker",
        "improved", "cost",
        "valid", "unverified",
        "flicker_band_amplitude", "%", "lower_is_better",
        "20", "0", "-20", 1,
        3u, 0u, 2u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_ae_policy", "ae_policy",
        "improved", "clean",
        "valid", "unverified",
        "backlight_subject_error", "code8", "lower_is_better",
        "45", "4.875", "-40.125", 1,
        3u, 0u, 2u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_ae_policy_nochange", "ae_policy",
        "no_significant_change", "clean",
        "valid", "unverified",
        "backlight_subject_error", "code8", "lower_is_better",
        "45", "45", "0", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_ae_policy_sidefx", "ae_policy",
        "improved", "cost",
        "valid", "unverified",
        "backlight_subject_error", "code8", "lower_is_better",
        "45", "4.875", "-40.125", 1,
        3u, 0u, 2u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_ae_stats", "ae_stats",
        "improved", "clean",
        "valid", "unverified",
        "ae_luma_error", "code8", "lower_is_better",
        "42", "12", "-30", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_ae_stats_nochange", "ae_stats",
        "no_significant_change", "clean",
        "valid", "unverified",
        "ae_luma_error", "code8", "lower_is_better",
        "42", "42", "0", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_ae_stats_sidefx", "ae_stats",
        "improved", "cost",
        "valid", "unverified",
        "ae_luma_error", "code8", "lower_is_better",
        "42", "12", "-30", 1,
        3u, 0u, 2u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_af_query", "af_query",
        "improved", "clean",
        "valid", "unverified",
        "af_query_latency_ms", "ms", "lower_is_better",
        "180", "45", "-135", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_af_query_nochange", "af_query",
        "no_significant_change", "clean",
        "valid", "unverified",
        "af_query_latency_ms", "ms", "lower_is_better",
        "180", "180", "0", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_af_query_sidefx", "af_query",
        "improved", "cost",
        "valid", "unverified",
        "af_query_latency_ms", "ms", "lower_is_better",
        "180", "45", "-135", 1,
        3u, 0u, 2u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_af_search", "af_search",
        "improved", "clean",
        "valid", "unverified",
        "af_focus_time_ms", "ms", "lower_is_better",
        "460", "40", "-420", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_af_search_nochange", "af_search",
        "no_significant_change", "clean",
        "valid", "unverified",
        "af_focus_time_ms", "ms", "lower_is_better",
        "460", "460", "0", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_af_search_sidefx", "af_search",
        "improved", "cost",
        "valid", "unverified",
        "af_focus_time_ms", "ms", "lower_is_better",
        "460", "80", "-380", 1,
        3u, 0u, 2u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_af_window", "af_window",
        "improved", "clean",
        "valid", "unverified",
        "af_window_peak_ratio", "ratio", "higher_is_better",
        "0.42", "0.86", "0.44", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_af_window_nochange", "af_window",
        "no_significant_change", "clean",
        "valid", "unverified",
        "af_window_peak_ratio", "ratio", "higher_is_better",
        "0.42", "0.42", "0", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_af_window_sidefx", "af_window",
        "improved", "cost",
        "valid", "unverified",
        "af_window_peak_ratio", "ratio", "higher_is_better",
        "0.42", "0.86", "0.44", 1,
        3u, 0u, 2u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_awb_control", "awb_control",
        "improved", "clean",
        "valid", "unverified",
        "awb_settle_time_ms", "ms", "lower_is_better",
        "540", "80", "-460", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_awb_control_nochange", "awb_control",
        "no_significant_change", "clean",
        "valid", "unverified",
        "awb_settle_time_ms", "ms", "lower_is_better",
        "540", "540", "0", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_awb_control_sidefx", "awb_control",
        "improved", "cost",
        "valid", "unverified",
        "awb_settle_time_ms", "ms", "lower_is_better",
        "540", "420", "-120", 1,
        3u, 0u, 2u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_awb_stats", "awb_stats",
        "improved", "clean",
        "valid", "unverified",
        "awb_chroma_error", "code8", "lower_is_better",
        "36", "9", "-27", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_awb_stats_nochange", "awb_stats",
        "no_significant_change", "clean",
        "valid", "unverified",
        "awb_chroma_error", "code8", "lower_is_better",
        "36", "36", "0", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_awb_stats_sidefx", "awb_stats",
        "improved", "cost",
        "valid", "unverified",
        "awb_chroma_error", "code8", "lower_is_better",
        "36", "9", "-27", 1,
        3u, 0u, 2u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_bypass", "bypass",
        "no_significant_change", "clean",
        "valid", "unverified",
        "bypass_readback_confirm_flag", "flag", "higher_is_better",
        "1", "1", "0", 1,
        4u, 0u, 3u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_bypass_nochange", "bypass",
        "unverified", "clean",
        "valid", "unverified",
        "bypass_readback_confirm_flag", "flag", "higher_is_better",
        "1", "1", "0", 1,
        4u, 0u, 3u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_bypass_sidefx", "bypass",
        "unverified", "cost",
        "valid", "unverified",
        "bypass_readback_confirm_flag", "flag", "higher_is_better",
        "1", "0", "-1", 1,
        4u, 0u, 3u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_day_night", "day_night",
        "improved", "clean",
        "valid", "unverified",
        "day_night_switch_latency_ms", "ms", "lower_is_better",
        "1450", "260", "-1190", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_day_night_nochange", "day_night",
        "no_significant_change", "clean",
        "valid", "unverified",
        "day_night_switch_latency_ms", "ms", "lower_is_better",
        "250", "250", "0", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_day_night_sidefx", "day_night",
        "improved", "cost",
        "valid", "unverified",
        "day_night_switch_latency_ms", "ms", "lower_is_better",
        "1450", "260", "-1190", 1,
        3u, 0u, 2u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_dummy", "dummy",
        "unverified", "unmeasured",
        "valid", "unverified",
        "dummy_interface_flag", "flag", "none",
        "0", "1", "1", 1,
        1u, 0u, 1u, 0u, 0u, 0u, 0u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_dummy_nochange", "dummy",
        "unverified", "unmeasured",
        "valid", "unverified",
        "dummy_interface_flag", "flag", "none",
        "0", "0", "0", 1,
        1u, 0u, 1u, 0u, 0u, 0u, 0u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_dummy_sidefx", "dummy",
        "unverified", "unmeasured",
        "valid", "unverified",
        "dummy_interface_flag", "flag", "none",
        "0", "0", "0", 1,
        1u, 0u, 1u, 0u, 0u, 0u, 0u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_init_gain", "init_gain",
        "unverified", "clean",
        "valid", "unverified",
        "init_ready_time_ms", "ms", "lower_is_better",
        "600", "150", "-450", 1,
        4u, 0u, 3u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_init_gain_nochange", "init_gain",
        "unverified", "clean",
        "valid", "unverified",
        "init_ready_time_ms", "ms", "lower_is_better",
        "600", "600", "0", 1,
        4u, 0u, 3u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_init_gain_sidefx", "init_gain",
        "unverified", "cost",
        "valid", "unverified",
        "init_ready_time_ms", "ms", "lower_is_better",
        "600", "520", "-80", 1,
        4u, 0u, 3u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_iq_load", "iq_load",
        "improved", "clean",
        "valid", "unverified",
        "iq_load_confirm_flag", "flag", "higher_is_better",
        "1", "1", "0", 1,
        4u, 0u, 3u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_iq_load_nochange", "iq_load",
        "no_significant_change", "clean",
        "valid", "unverified",
        "iq_load_confirm_flag", "flag", "higher_is_better",
        "1", "1", "0", 1,
        4u, 0u, 3u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_iq_load_sidefx", "iq_load",
        "improved", "cost",
        "valid", "unverified",
        "iq_load_confirm_flag", "flag", "higher_is_better",
        "1", "1", "0", 1,
        4u, 0u, 3u, 1u, 1u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_rgbir", "rgbir",
        "unverified", "clean",
        "valid", "unverified",
        "ir_capability_flag", "flag", "none",
        "0", "1", "1", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_rgbir_nochange", "rgbir",
        "unverified", "clean",
        "valid", "unverified",
        "ir_capability_flag", "flag", "none",
        "0", "0", "0", 1,
        3u, 0u, 2u, 1u, 0u, 0u, 1u
    },
    {
        "trace45", /* fixture_set */
        2, /* kind */
        "synthetic_rgbir_sidefx", "rgbir",
        "unverified", "cost",
        "valid", "unverified",
        "ir_capability_flag", "flag", "none",
        "0", "1", "1", 1,
        3u, 0u, 2u, 1u, 1u, 0u, 1u
    },
};

const qa_html_case_expect *qa_html_cases(size_t *count)
{
    if (count != NULL) {
        *count = sizeof(k_cases) / sizeof(k_cases[0]);
    }
    return k_cases;
}

const qa_html_case_expect *qa_html_find_case(const char *case_id)
{
    size_t i;
    if (case_id == NULL) {
        return NULL;
    }
    for (i = 0u; i < sizeof(k_cases) / sizeof(k_cases[0]); ++i) {
        if (strcmp(k_cases[i].case_id, case_id) == 0) {
            return &k_cases[i];
        }
    }
    return NULL;
}

int qa_html_expected_validate(char *err, size_t err_cap)
{
    size_t i;
    size_t j;
    size_t image_count = 0u;
    size_t trace_count = 0u;
    size_t metrics_total = 0u;
    size_t invalid_total = 0u;
    size_t roi_total = 0u;
    size_t ref_total = 0u;
    static const char *const image_modules[] = {
        "3dnr", "hdr", "wdr", "alsc", "ccm", "demosaic", "dpc", "despike",
        "luma_nr", "chroma_nr", "sharpness", "obc", "lsc", "crosstalk",
        "false_color", "pfc", "color_to_gray", "hsv", "saturation",
        "contrast_brightness", "gamma", "adaptive_gamma", "color_transform",
        "dehaze", "temperature_compensation"
    };
    static const char *const trace_modules[] = {
        "rgbir", "ae_stats", "ae_control", "ae_flicker", "ae_policy",
        "awb_stats", "awb_control", "af_query", "af_window", "af_search",
        "init_gain", "bypass", "iq_load", "dummy", "day_night"
    };
    size_t seen_modules[128];
    memset(seen_modules, 0, sizeof(seen_modules));

    if (err != NULL && err_cap > 0u) { err[0] = '\0'; }
    for (i = 0u; i < sizeof(k_cases) / sizeof(k_cases[0]); ++i) {
        const qa_html_case_expect *c = &k_cases[i];
        if (c->case_id[0] == '\0' || c->module[0] == '\0' || c->outcome[0] == '\0' ||
            c->side_effect[0] == '\0' || c->first_target_id[0] == '\0' ||
            c->first_target_unit[0] == '\0' || c->first_target_direction[0] == '\0') {
            if (err != NULL && err_cap > 0u) { (void)snprintf(err, err_cap, "case %lu has empty required field", (unsigned long)i); }
            return -1;
        }
        if (c->metric_count == 0u || c->metric_count > 16u || c->invalid_metric_count > c->metric_count ||
            c->target_metric_count == 0u || c->target_metric_count > c->metric_count ||
            c->side_metric_count > c->metric_count ||
            c->target_metric_count + c->side_metric_count != c->metric_count ||
            c->shown_side_cards > c->side_metric_count || c->reference_count > 8u) {
            if (err != NULL && err_cap > 0u) { (void)snprintf(err, err_cap, "case %s has inconsistent counts", c->case_id); }
            return -1;
        }
        if (c->fixture_set[0] == '\0') {
            if (err != NULL && err_cap > 0u) { (void)snprintf(err, err_cap, "case %s has no fixture set", c->case_id); }
            return -1;
        }
        for (j = 0u; j < i; ++j) {
            if (strcmp(k_cases[j].case_id, c->case_id) == 0) {
                if (err != NULL && err_cap > 0u) { (void)snprintf(err, err_cap, "duplicate case_id %s", c->case_id); }
                return -1;
            }
        }
        metrics_total += c->metric_count;
        invalid_total += c->invalid_metric_count;
        if (c->kind == QA_HTML_KIND_IMAGE) {
            ++image_count;
            roi_total += c->roi_count;
            if (c->roi_count == 0u || c->roi_count > 16u || c->reference_count != 0u ||
                c->log_format[0] != '\0' || c->hardware_evidence[0] != '\0' ||
                (strcmp(c->outcome, "improved") != 0 && strcmp(c->outcome, "improved_with_cost") != 0 &&
                 strcmp(c->outcome, "no_significant_change") != 0 && strcmp(c->outcome, "worse") != 0 &&
                 strcmp(c->outcome, "unverified") != 0)) {
                if (err != NULL && err_cap > 0u) { (void)snprintf(err, err_cap, "bad image case %s", c->case_id); }
                return -1;
            }
            for (j = 0u; j < sizeof(image_modules) / sizeof(image_modules[0]); ++j) {
                if (strcmp(c->module, image_modules[j]) == 0) { ++seen_modules[j]; break; }
            }
            if (j == sizeof(image_modules) / sizeof(image_modules[0])) {
                if (err != NULL && err_cap > 0u) { (void)snprintf(err, err_cap, "unknown image module %s", c->module); }
                return -1;
            }
        } else if (c->kind == QA_HTML_KIND_TRACE) {
            ++trace_count;
            ref_total += c->reference_count;
            if (c->roi_count != 0u || strcmp(c->log_format, "valid") != 0 ||
                strcmp(c->hardware_evidence, "unverified") != 0 ||
                (strcmp(c->outcome, "improved") != 0 && strcmp(c->outcome, "no_significant_change") != 0 &&
                 strcmp(c->outcome, "unverified") != 0) ||
                (strcmp(c->module, "dummy") == 0 && strcmp(c->outcome, "unverified") != 0) ||
                (strcmp(c->module, "dummy") == 0 && strcmp(c->side_effect, "unmeasured") != 0)) {
                if (err != NULL && err_cap > 0u) { (void)snprintf(err, err_cap, "bad trace case %s", c->case_id); }
                return -1;
            }
            for (j = 0u; j < sizeof(trace_modules) / sizeof(trace_modules[0]); ++j) {
                if (strcmp(c->module, trace_modules[j]) == 0) { ++seen_modules[32u + j]; break; }
            }
            if (j == sizeof(trace_modules) / sizeof(trace_modules[0])) {
                if (err != NULL && err_cap > 0u) { (void)snprintf(err, err_cap, "unknown trace module %s", c->module); }
                return -1;
            }
        } else {
            if (err != NULL && err_cap > 0u) { (void)snprintf(err, err_cap, "bad kind in %s", c->case_id); }
            return -1;
        }
    }
    if (image_count != QA_HTML_IMAGE_CASE_COUNT || trace_count != QA_HTML_TRACE_CASE_COUNT ||
        image_count + trace_count != QA_HTML_CASE_COUNT) {
        if (err != NULL && err_cap > 0u) { (void)snprintf(err, err_cap, "case totals image=%lu trace=%lu", (unsigned long)image_count, (unsigned long)trace_count); }
        return -1;
    }
    for (j = 0u; j < 25u; ++j) {
        if (seen_modules[j] < 3u) {
            if (err != NULL && err_cap > 0u) { (void)snprintf(err, err_cap, "image module %s has <3 cases", image_modules[j]); }
            return -1;
        }
    }
    for (j = 0u; j < 15u; ++j) {
        if (seen_modules[32u + j] != 3u) {
            if (err != NULL && err_cap > 0u) { (void)snprintf(err, err_cap, "trace module %s is not 3 cases", trace_modules[j]); }
            return -1;
        }
    }
    if (metrics_total != 758u || invalid_total != 10u || roi_total != 178u || ref_total != 42u) {
        if (err != NULL && err_cap > 0u) { (void)snprintf(err, err_cap, "frozen totals metrics=%lu invalid=%lu roi=%lu refs=%lu", (unsigned long)metrics_total, (unsigned long)invalid_total, (unsigned long)roi_total, (unsigned long)ref_total); }
        return -1;
    }
    return 0;
}

const char *qa_html_fixture_set_dir(const char *fixture_set)
{
    if (fixture_set == NULL) { return NULL; }
    if (strcmp(fixture_set, "legacy19") == 0) { return "samples_legacy19"; }
    if (strcmp(fixture_set, "detail15") == 0) { return "samples_detail15"; }
    if (strcmp(fixture_set, "optics16") == 0) { return "samples_optics16"; }
    if (strcmp(fixture_set, "render27") == 0) { return "samples_render27"; }
    if (strcmp(fixture_set, "trace45") == 0) { return "samples_trace45"; }
    return NULL;
}
