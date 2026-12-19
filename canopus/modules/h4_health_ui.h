#ifndef H4_HEALTH_UI_H
#define H4_HEALTH_UI_H

#include "canopus_ui.h"

/* Keep each section in normal scroll flow. Fixed heights would clip wrapped
 * captions on the watch. The renderer owns row geometry and native fonts. */
static inline void h4_card(const struct canopus_context_v1 *ctx,
                           struct canopus_ui_tree_v1 *tree, uint32_t key,
                           uint32_t background)
{
    struct canopus_ui_layout_v1 layout = CANOPUS_UI_LAYOUT_DEFAULT;
    struct canopus_ui_style_v1 style = CANOPUS_UI_STYLE_DEFAULT;
    struct canopus_ui_visual_v1 visual = CANOPUS_UI_VISUAL_DEFAULT;
    layout.padding_top = 14;
    layout.padding_bottom = 16;
    layout.padding_left = layout.padding_right = 12;
    layout.margin_bottom = 6;
    layout.gap = 8;
    style.corner_radius = 26;
    visual.flags = CANOPUS_UI_VISUAL_FLAG_BACKGROUND_RGB;
    visual.background_rgb = background;
    if (ctx->ui->node_set_layout) (void)ctx->ui->node_set_layout(tree, key, &layout);
    if (ctx->ui->node_set_style) (void)ctx->ui->node_set_style(tree, key, &style);
    if (ctx->ui->node_set_visual) (void)ctx->ui->node_set_visual(tree, key, &visual);
}

/* Smoothstep in permille. Only the visual follows this curve. */
static inline uint32_t h4_breath_fill(uint32_t phase)
{
    return (phase * phase * (3000u - 2u * phase) + 500000u) / 1000000u;
}
#endif
