#ifndef SYNTH_P0_SCENES_H
#define SYNTH_P0_SCENES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define P0_WIDTH 96u
#define P0_HEIGHT 64u
#define P0_FRAME_BYTES (P0_WIDTH * P0_HEIGHT * 3u / 2u)
#define P0_SEQUENCE_FRAMES 64u

typedef enum {
    P0_CHART = 0,
    P0_LUMA,
    P0_CHROMA,
    P0_SCENE_COUNT
} p0_scene_id;

typedef enum {
    P0_BENEFIT = 0,
    P0_COST,
    P0_IDENTITY,
    P0_VARIANT_COUNT
} p0_variant;

typedef struct {
    const char *name;
    unsigned x, y, width, height;
    bool primary;
} p0_roi;

typedef struct {
    const char *module;
    const char *scene;
    const char *baseline;
    const char *candidate[P0_VARIANT_COUNT];
    unsigned frames;
    const p0_roi *rois;
    size_t roi_count;
} p0_scene;

typedef struct {
    uint32_t y, u, v;
} p0_noise;

extern const p0_scene p0_scenes[P0_SCENE_COUNT];
extern const char *const p0_variant_names[P0_VARIANT_COUNT];

void p0_noise_reset(p0_noise *noise, p0_scene_id scene, bool arm_b);
void p0_render(uint8_t frame[P0_FRAME_BYTES], p0_scene_id scene, p0_variant variant, bool arm_b, p0_noise *noise);

#endif
