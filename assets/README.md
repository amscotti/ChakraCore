# AgniJS Brand Assets

All assets in this directory are deterministically derived from the single
approved **Geometric "A" Flame** master lockup so the flame mark and `AgniJS`
wordmark geometry remain identical across every light, dark, and transparent
variant.

## Files

| File | Dimensions | Format | Background | Intended Use |
|---|---|---|---|---|
| `agnijs-banner-dark.png` | `1200 x 360` | RGB PNG | `#0D1117` | GitHub README header (dark mode) |
| `agnijs-banner-light.png` | `1200 x 360` | RGB PNG | `#FFFFFF` | GitHub README header (light mode) |
| `agnijs-banner-transparent-light-text.png` | `1200 x 360` | RGBA PNG | Transparent | Dark slides, docs, and web headers |
| `agnijs-banner-transparent-dark-text.png` | `1200 x 360` | RGBA PNG | Transparent | Light slides, docs, and web headers |
| `agnijs-icon.png` | `512 x 512` | RGBA PNG | Transparent | Standalone mark, favicons, stickers, overlays |
| `agnijs-icon-dark.png` | `512 x 512` | RGB PNG | `#0D1117` | Square dark avatar / org profile icon |
| `agnijs-icon-light.png` | `512 x 512` | RGB PNG | `#FFFFFF` | Square light avatar / app icon |
| `agnijs-social-preview.png` | `1280 x 640` | RGB PNG | `#0D1117` | GitHub repository social preview (Open Graph) |

## Color Palette

| Role | Hex |
|---|---|
| Dark background | `#0D1117` |
| Light background | `#FFFFFF` |
| Light wordmark (`Agni`) | `#F0F6FC` |
| Dark wordmark (`Agni`) | `#111827` |
| Ember orange (`JS` / flame) | `#EA580C` |
| Amber gold (flame highlight) | `#FBBF24` |

## Usage

- GitHub README uses `<picture>` with `prefers-color-scheme` to serve
  `agnijs-banner-dark.png` and `agnijs-banner-light.png` automatically.
- Upload `agnijs-social-preview.png` under **Settings -> General -> Social
  preview** on GitHub.
- Keep generous clear space around the flame mark and wordmark; do not distort
  aspect ratios or recolor the flame away from its amber-to-ember palette.
