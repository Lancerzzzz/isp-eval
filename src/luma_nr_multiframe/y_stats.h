#ifndef ISP_EVAL_Y_STATS_H
#define ISP_EVAL_Y_STATS_H
#include "isp_eval/p0.h"

enum { Y_MIN_SCORING = 16, Y_SAMPLE_SIDE = 16, Y_SAMPLE_MAX = 256, Y_ANCHOR_MAX = 144 };

typedef struct y_phase {
    unsigned select, first, gap, last;
} y_phase;

typedef struct y_patch {
    const isp_eval_roi *roi;
    isp_eval_p0_roi_kind kind;
    size_t pixels, samples;
    uint16_t *total[2], *select, *group[2][2];
    uint32_t *squares[2];
    uint8_t *history[2];
    uint8_t *short_samples[2];
    unsigned short_cols, short_rows;
    uint8_t *edge;
    uint64_t fingerprints[2][ISP_EVAL_P0_MAX_NR_FRAMES];
    uint16_t anchor[3][2][Y_ANCHOR_MAX]; /* Y/U/V, first view per arm */
    double quadrants[2][ISP_EVAL_P0_MAX_NR_FRAMES][4];
    uint64_t mean_sum[3][2];
    uint64_t uv_split_sum[2][2][2]; /* channel, arm, non-overlapping time group */
    double mean_min[3][2], mean_max[3][2], max_clip[2];
    uint8_t uv_cross[2][9]; /* first index + 1 at each signed offset */
    bool uv_epoch[2][2]; /* first reference epoch votes, UV x arm */
    unsigned uv_scope;
    bool repeated, motion_y, cross_y, shift_uv, local_y;
} y_patch;

typedef struct y_detail {
    double power[2], disagreement[2], shape;
    size_t coeff;
    bool evidence, loss, artifact;
    unsigned local_x, local_y, scale, width, height;
    const isp_eval_roi *roi;
} y_detail;

typedef struct y_anchor_vote {
    bool agree, shift;
    unsigned offset;
} y_anchor_vote;

typedef enum y_geometry {
    Y_GEOMETRY_UNKNOWN, Y_GEOMETRY_SAME, Y_GEOMETRY_SHIFT
} y_geometry;

typedef struct y_temporal {
    double departure;
    bool valid, dependent;
} y_temporal;

typedef struct y_pairing {
    double zero, peak;
    int lag;
    bool valid, suspect;
} y_pairing;

typedef enum y_short_result {
    Y_SHORT_TOO_FEW_FRAMES, Y_SHORT_SPATIAL_SUPPORT, Y_SHORT_SPATIAL_DEPENDENCE, Y_SHORT_TEMPORAL_DEPENDENCE,
    Y_SHORT_SPLIT_DISAGREEMENT, Y_SHORT_NEAR_FLOOR, Y_SHORT_NO_CONSENSUS, Y_SHORT_GAIN, Y_SHORT_REVERSE, Y_SHORT_SAME
} y_short_result;

enum { Y_SHORT_SIDE = 6, Y_SHORT_BLOCK_SAMPLES = 36, Y_SHORT_MAX_AXIS = 4, Y_SHORT_MIN_BLOCKS = 8 };

typedef struct y_local_work y_local_work;
typedef struct y_local_time {
    int offset;
    unsigned lag, arm, tiles, support, first_x, first_y;
} y_local_time;

size_t y_local_work_size(void);
y_local_time y_patch_local_time(const y_patch *p, unsigned n, y_local_work *work);

y_phase y_group_phase(unsigned n);
bool y_patch_init(y_patch *p, const isp_eval_p0_region *r, unsigned n, size_t *bytes);
void y_patch_free(y_patch *p);
uint64_t y_patch_push(y_patch *p, const isp_eval_frame_view *v, unsigned arm, unsigned t,
                      y_phase phase, uint64_t h);
y_anchor_vote y_anchor(const y_patch *p, const isp_eval_frame_view *v, unsigned channel, const uint16_t *ref);
void y_anchor_take(const y_patch *p, const isp_eval_frame_view *v, unsigned channel, uint16_t *dst);
bool y_uv_spatial_vote(const y_patch *p, const isp_eval_frame_view *v, unsigned channel,
                      const uint16_t *ref, unsigned offset);
double y_patch_sse(const y_patch *p, unsigned arm, unsigned n);
y_temporal y_patch_temporal(const y_patch *p, unsigned arm, unsigned n);
bool y_patch_common_drift(const y_patch *p, unsigned arm, unsigned n);
y_pairing y_patch_pairing(const y_patch *p, unsigned n);
y_short_result y_patch_short(const y_patch *p, unsigned n, const double full[2]);
const char *y_short_reason(y_short_result code);
y_short_result y_short_direction(double a, double b);
y_detail y_patch_detail(y_patch *p, y_phase phase);
y_detail y_patch_unshifted_detail(const y_patch *p, y_phase phase);
bool y_better_detail(y_detail a, y_detail b);
bool y_patch_coarse_structure(const y_patch *p, y_phase phase, unsigned n);
bool y_interior_level(const y_patch *p, y_phase phase, double change);
bool y_detail_crop_ambiguous(const y_patch *p, y_phase phase, const y_detail *detail);
y_geometry y_detail_geometry(const y_patch *p, y_phase phase, const y_detail *detail);
bool y_mask_local_shift(y_patch *p, y_phase phase, unsigned *first_x, unsigned *first_y);

enum { Y_LOCAL_SHIFT_MASK = 4 };

#endif
