/*
 * Inline CSS for the single-file offline HTML report (no external resources).
 * Split into separate string literals below 4095 bytes each so the C11
 * -Wpedantic -Woverlength-strings baseline stays at zero warnings.
 */
#include "html_internal.h"

static const char k_style_part_1[] =
    ":root{color-scheme:light dark;"
    "--bg:#f5f7fa;--panel:#ffffff;--text:#1b2430;--muted:#5a6676;"
    "--border:#d8dee7;--code-bg:#eef2f6;--accent:#1f5f8b;"
    "--good-bg:#e3f4ea;--good-fg:#155b34;--good-br:#9ed4b4;"
    "--bad-bg:#fdebea;--bad-fg:#8a1f17;--bad-br:#f0b3ad;"
    "--warn-bg:#fff4d6;--warn-fg:#7a4d00;--warn-br:#e7c66b;"
    "--neutral-bg:#eef1f5;--neutral-fg:#3c4654;--neutral-br:#c6ced9;"
    "--info-bg:#e6f0fa;--info-fg:#16476e;--info-br:#a9c9e6;"
    "--synth-bg:#f3e8ff;--synth-fg:#5b2a86;--synth-br:#c9a8e8;}\n"
    "@media (prefers-color-scheme:dark){:root{"
    "--bg:#11161d;--panel:#19212b;--text:#e7edf4;--muted:#9aa8b8;"
    "--border:#33404f;--code-bg:#222c38;--accent:#7cc0ee;"
    "--good-bg:#123222;--good-fg:#a8e6c3;--good-br:#2c6a49;"
    "--bad-bg:#3a1b18;--bad-fg:#f4b5ae;--bad-br:#7a3a33;"
    "--warn-bg:#3a2e12;--warn-fg:#f0d58a;--warn-br:#7c6626;"
    "--neutral-bg:#232d39;--neutral-fg:#cbd5e1;--neutral-br:#48586b;"
    "--info-bg:#162b3f;--info-fg:#b7d9f5;--info-br:#2f5a7f;"
    "--synth-bg:#2d1d3d;--synth-fg:#ddc2f5;--synth-br:#6f4a91;}}\n"
    "*{box-sizing:border-box}\n"
    "html{-webkit-text-size-adjust:100%}\n"
    "body{margin:0;padding:1rem 1rem 2.5rem;background:var(--bg);color:var(--text);"
    "font-family:-apple-system,BlinkMacSystemFont,\"Segoe UI\",\"PingFang SC\",\"Hiragino Sans GB\","
    "\"Microsoft YaHei\",\"Noto Sans CJK SC\",sans-serif;font-size:15px;line-height:1.6}\n"
    "main{max-width:1120px;margin:0 auto}\n"
    "header.hero,section{background:var(--panel);border:1px solid var(--border);border-radius:10px;"
    "padding:1rem 1.15rem;margin:0 0 1rem}\n"
    "header.hero{border-left:5px solid var(--accent)}\n"
    ".eyebrow{font-size:.8rem;letter-spacing:.04em;color:var(--muted)}\n"
    "h1{font-size:1.55rem;line-height:1.3;margin:.25rem 0 .35rem;overflow-wrap:anywhere}\n"
    "h2{font-size:1.12rem;margin:0 0 .65rem}\n"
    "h3{font-size:.98rem;margin:.9rem 0 .45rem}\n"
    "p{margin:.4rem 0}\n"
    "code,.mono{font-family:ui-monospace,SFMono-Regular,Consolas,\"Liberation Mono\",Menlo,monospace;"
    "font-size:.88em;background:var(--code-bg);padding:.05em .28em;border-radius:4px;"
    "overflow-wrap:anywhere;word-break:break-word}\n"
    ".muted{color:var(--muted)}\n"
    ".meta{color:var(--muted);margin:.2rem 0 .55rem;overflow-wrap:anywhere}\n"
    ".badges{display:flex;flex-wrap:wrap;gap:.4rem;margin:.5rem 0}\n"
    ".badge,.pill{display:inline-block;padding:.18rem .55rem;border-radius:999px;"
    "border:1px solid var(--neutral-br);background:var(--neutral-bg);color:var(--neutral-fg);"
    "font-size:.82rem;font-weight:600;line-height:1.45;overflow-wrap:anywhere}\n"
    ".st-good{background:var(--good-bg);color:var(--good-fg);border-color:var(--good-br)}\n"
    ".st-bad{background:var(--bad-bg);color:var(--bad-fg);border-color:var(--bad-br)}\n"
    ".st-warn,.st-unknown{background:var(--warn-bg);color:var(--warn-fg);border-color:var(--warn-br)}\n"
    ".st-neutral{background:var(--neutral-bg);color:var(--neutral-fg);border-color:var(--neutral-br)}\n"
    ".st-info{background:var(--info-bg);color:var(--info-fg);border-color:var(--info-br)}\n"
    ".badge-synth{background:var(--synth-bg);color:var(--synth-fg);border-color:var(--synth-br)}\n"
    ".badge-real{background:var(--info-bg);color:var(--info-fg);border-color:var(--info-br)}\n"
    ".banner{border:1px solid var(--warn-br);background:var(--warn-bg);color:var(--warn-fg);"
    "border-radius:8px;padding:.55rem .7rem;margin:.55rem 0;font-size:.9rem;overflow-wrap:anywhere}\n"
    ".banner.synth{border-color:var(--synth-br);background:var(--synth-bg);color:var(--synth-fg)}\n"
    ".explain{font-size:1rem;margin:.65rem 0 .2rem;padding:.6rem .75rem;border-left:3px solid var(--accent);"
    "background:var(--code-bg);border-radius:0 6px 6px 0;overflow-wrap:anywhere}\n"
    ".result-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:.6rem;"
    "margin:.7rem 0 .2rem}\n"
    ".result-card{border:1px solid var(--border);border-radius:8px;padding:.55rem .7rem;"
    "background:var(--bg);min-width:0}\n"
    ".result-card .label{color:var(--muted);font-size:.8rem;display:block}\n"
    ".result-card .value{font-weight:700;font-size:.95rem;overflow-wrap:anywhere}\n";

static const char k_style_part_2[] =
    ".cards{display:grid;grid-template-columns:repeat(auto-fit,minmax(250px,1fr));gap:.65rem;margin:.5rem 0}\n"
    ".metric-card{border:1px solid var(--border);border-radius:8px;padding:.6rem .7rem;"
    "background:var(--bg);min-width:0}\n"
    ".metric-card.invalid{border-color:var(--bad-br);background:var(--bad-bg);color:var(--bad-fg)}\n"
    ".metric-head{display:flex;flex-wrap:wrap;gap:.35rem;align-items:center;margin-bottom:.2rem}\n"
    ".metric-label{color:var(--muted);font-size:.86rem;margin-bottom:.35rem;overflow-wrap:anywhere}\n"
    ".metric-values{display:flex;flex-wrap:wrap;gap:.3rem .85rem;font-size:.88rem}\n"
    ".metric-values b{overflow-wrap:anywhere}\n"
    ".invalid-text{font-weight:600;overflow-wrap:anywhere}\n"
    ".note{border:1px solid var(--border);border-radius:8px;background:var(--bg);padding:.55rem .7rem;"
    "margin:.5rem 0;overflow-wrap:anywhere}\n"
    ".note.warn{border-color:var(--warn-br);background:var(--warn-bg);color:var(--warn-fg)}\n"
    "ul.evidence{margin:.4rem 0;padding-left:1.15rem}\n"
    "ul.evidence li{margin:.25rem 0;overflow-wrap:anywhere}\n"
    "details.fold{border:1px solid var(--border);border-radius:8px;padding:.35rem .6rem;"
    "margin:.6rem 0;background:var(--bg)}\n"
    "details.fold>summary{cursor:pointer;font-weight:600;padding:.2rem 0}\n"
    ".table-wrap{overflow-x:auto;margin:.45rem 0}\n"
    "table{border-collapse:collapse;width:100%;font-size:.86rem}\n"
    "th,td{border:1px solid var(--border);padding:.35rem .45rem;text-align:left;vertical-align:top;"
    "overflow-wrap:anywhere}\n"
    "th{background:var(--code-bg);font-weight:600;white-space:nowrap}\n"
    "td.num{white-space:nowrap}\n"
    ".kv{width:100%}\n"
    ".kv th{width:12rem}\n"
    ".crop-roi{border:1px solid var(--border);border-radius:8px;padding:.7rem;margin:.8rem 0;"
    "background:var(--bg)}\n"
    ".crop-roi h3{margin-top:0;overflow-wrap:anywhere}\n"
    ".crop-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:.75rem}\n"
    "figure.crop-figure{margin:0;border:1px solid var(--border);border-radius:8px;padding:.5rem;"
    "background:var(--panel);min-width:0}\n"
    "figure.crop-figure figcaption{font-weight:600;margin-bottom:.35rem;overflow-wrap:anywhere}\n"
    ".orig-toggle{position:absolute;opacity:0;width:1px;height:1px;pointer-events:none}\n"
    ".zoom-btn{display:inline-block;cursor:pointer;font-size:.8rem;padding:.12rem .5rem;"
    "border:1px solid var(--border);border-radius:6px;background:var(--code-bg);color:var(--text);"
    "margin-bottom:.35rem;user-select:none}\n"
    ".orig-toggle:checked~.zoom-btn{border-color:var(--accent);color:var(--accent);font-weight:700}\n"
    ".img-stage{overflow:auto;max-width:100%;max-height:65vh;border:1px solid var(--border);"
    "border-radius:6px;background:var(--code-bg)}\n"
    ".img-stage img{display:block;width:100%;max-width:100%;height:auto;image-rendering:pixelated}\n"
    ".orig-toggle:checked~.img-stage{max-height:none}\n"
    ".orig-toggle:checked~.img-stage img{width:auto;max-width:none;height:auto}\n"
    ".img-missing{border:1px dashed var(--bad-br);border-radius:6px;background:var(--bad-bg);"
    "color:var(--bad-fg);padding:.6rem;font-size:.86rem;overflow-wrap:anywhere}\n"
    ".caption{font-size:.8rem;color:var(--muted);margin-top:.3rem;overflow-wrap:anywhere}\n"
    "footer{color:var(--muted);font-size:.84rem;border-top:1px solid var(--border);margin-top:1.2rem;"
    "padding-top:.7rem;overflow-wrap:anywhere}\n"
    "footer p{margin:.3rem 0}\n";

static const char k_style_part_3[] =
    "@media (max-width:640px){"
    "body{padding:.65rem .55rem 2rem;font-size:14px}"
    "header.hero,section{padding:.75rem .7rem;border-radius:8px}"
    "h1{font-size:1.25rem}"
    ".cards,.result-grid,.crop-grid{grid-template-columns:1fr}"
    "th{white-space:normal}"
    ".kv th{width:8.5rem}}\n"
    "@media print{:root{color-scheme:light;"
    "--bg:#ffffff;--panel:#ffffff;--text:#000000;--muted:#333333;--border:#888888;--code-bg:#f2f2f2;"
    "--accent:#000000;--good-bg:#ffffff;--good-fg:#000000;--good-br:#888888;"
    "--bad-bg:#ffffff;--bad-fg:#000000;--bad-br:#888888;--warn-bg:#ffffff;--warn-fg:#000000;"
    "--warn-br:#888888;--neutral-bg:#ffffff;--neutral-fg:#000000;--neutral-br:#888888;"
    "--info-bg:#ffffff;--info-fg:#000000;--info-br:#888888;--synth-bg:#ffffff;--synth-fg:#000000;"
    "--synth-br:#888888}"
    "body{background:#fff;color:#000;padding:0;font-size:10.5pt}"
    "main{max-width:none}"
    "header.hero,section{border:1px solid #888;break-inside:auto}"
    ".zoom-btn,.orig-toggle{display:none}"
    ".img-stage{max-height:none;overflow:visible}"
    ".img-stage img{width:auto;max-width:100%;height:auto}"
    "details.fold{border:1px solid #888;break-inside:auto}"
    "details.fold>summary{list-style:none}"
    "th{background:#eee}"
    ".table-wrap{overflow:visible}"
    "table{font-size:9pt}}\n";

static const char *const k_style_parts[] = {
    k_style_part_1,
    k_style_part_2,
    k_style_part_3,
};

size_t isp_eval_html_style_part_count(void)
{
    return sizeof(k_style_parts) / sizeof(k_style_parts[0]);
}

const char *isp_eval_html_style_part(size_t index)
{
    if (index >= isp_eval_html_style_part_count()) {
        return "";
    }
    return k_style_parts[index];
}
