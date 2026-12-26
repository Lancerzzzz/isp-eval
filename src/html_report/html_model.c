/*
 * Model helpers for the v0.6 offline visual report contract.
 * Pure C11 + standard C library; no file or network access.
 */
#include "isp_eval/html_report.h"

#include <stdlib.h>
#include <string.h>

bool isp_eval_html_copy_text(char *dst, size_t cap, const char *src)
{
    size_t len;

    if (dst == NULL || cap == 0u) {
        return false;
    }
    dst[0] = '\0';
    if (src == NULL) {
        return false;
    }
    len = strlen(src);
    if (len >= cap) {
        return false;
    }
    memcpy(dst, src, len + 1u);
    return true;
}

void isp_eval_html_report_init(isp_eval_html_report *report)
{
    if (report == NULL) {
        return;
    }
    memset(report, 0, sizeof(*report));
}

void isp_eval_html_report_free(isp_eval_html_report *report)
{
    /* The report model is fixed-layout and owns no heap memory. */
    (void)report;
}

isp_eval_html_metric *isp_eval_html_report_add_metric(isp_eval_html_report *report)
{
    isp_eval_html_metric *entry;

    if (report == NULL || report->metric_count >= (size_t)ISP_EVAL_HTML_MAX_METRICS) {
        return NULL;
    }
    entry = &report->metrics[report->metric_count];
    memset(entry, 0, sizeof(*entry));
    ++report->metric_count;
    return entry;
}

isp_eval_html_crop_entry *isp_eval_html_report_add_crop(isp_eval_html_report *report, const char *roi)
{
    isp_eval_html_crop_entry *entry;

    if (report == NULL || roi == NULL || roi[0] == '\0') {
        return NULL;
    }
    if (report->crop_count >= (size_t)ISP_EVAL_HTML_MAX_CROPS) {
        return NULL;
    }
    entry = &report->crops[report->crop_count];
    memset(entry, 0, sizeof(*entry));
    if (!isp_eval_html_copy_text(entry->roi, sizeof(entry->roi), roi)) {
        return NULL;
    }
    ++report->crop_count;
    return entry;
}

isp_eval_html_crop_error *isp_eval_html_report_add_crop_error(isp_eval_html_report *report)
{
    isp_eval_html_crop_error *entry;

    if (report == NULL || report->crop_error_count >= (size_t)ISP_EVAL_HTML_MAX_CROP_ERRORS) {
        return NULL;
    }
    entry = &report->crop_errors[report->crop_error_count];
    memset(entry, 0, sizeof(*entry));
    ++report->crop_error_count;
    return entry;
}

isp_eval_html_reference *isp_eval_html_report_add_reference(isp_eval_html_report *report)
{
    isp_eval_html_reference *entry;

    if (report == NULL || report->reference_count >= (size_t)ISP_EVAL_HTML_MAX_REFERENCES) {
        return NULL;
    }
    entry = &report->references[report->reference_count];
    memset(entry, 0, sizeof(*entry));
    ++report->reference_count;
    return entry;
}

void isp_eval_html_images_init(isp_eval_html_images *images)
{
    if (images == NULL) {
        return;
    }
    memset(images, 0, sizeof(*images));
}

void isp_eval_html_images_free(isp_eval_html_images *images)
{
    size_t i;

    if (images == NULL) {
        return;
    }
    for (i = 0; i < images->roi_count; ++i) {
        free(images->rois[i].off.data_uri);
        free(images->rois[i].on.data_uri);
        free(images->rois[i].ab.data_uri);
        free(images->rois[i].diff.data_uri);
    }
    free(images->rois);
    memset(images, 0, sizeof(*images));
}

isp_eval_html_roi_images *isp_eval_html_images_add_roi(isp_eval_html_images *images, const char *roi)
{
    isp_eval_html_roi_images *grown;
    isp_eval_html_roi_images *entry;
    size_t new_count;
    size_t len;

    if (images == NULL || roi == NULL || roi[0] == '\0') {
        return NULL;
    }
    len = strlen(roi);
    if (len >= sizeof(entry->roi)) {
        return NULL;
    }
    if (images->roi_count >= (size_t)ISP_EVAL_HTML_MAX_CROPS) {
        return NULL;
    }
    new_count = images->roi_count + 1u;
    if (new_count > (size_t)-1 / sizeof(*images->rois)) {
        return NULL;
    }
    grown = (isp_eval_html_roi_images *)realloc(images->rois, new_count * sizeof(*images->rois));
    if (grown == NULL) {
        return NULL;
    }
    images->rois = grown;
    entry = &images->rois[images->roi_count];
    memset(entry, 0, sizeof(*entry));
    memcpy(entry->roi, roi, len + 1u);
    images->roi_count = new_count;
    return entry;
}
