# Stele inspector design system

Status: **Designed**. Nothing in this document has been built yet. It is the visual and interaction specification for `stele-inspect`, the host-side web inspector described in [INSPECTOR-UI.md](INSPECTOR-UI.md). Every later UI change must follow this file. Where this file and a prompt or a mock-up disagree, this file wins.

Contents

1. [References and what to take from each](#1-references-and-what-to-take-from-each)
2. [Look and feel in words](#2-look-and-feel-in-words)
3. [Design tokens](#3-design-tokens)
4. [Component specifications](#4-component-specifications)
5. [Screens](#5-screens)
6. [Motion specification](#6-motion-specification)
7. [Accessibility](#7-accessibility)
8. [Responsive rules](#8-responsive-rules)
9. [Implementation notes](#9-implementation-notes)
10. [Do not](#10-do-not)
11. [Replica fidelity](#11-replica-fidelity)
12. [Sources and evidence](#12-sources-and-evidence)

---

## 1. References and what to take from each

The inspector deliberately replicates the visual language of two image-curation products. We replicate **style, not brand**: layout patterns, palette, typography feel, motion and controls. We never copy their logos, names, wordmarks, copy text, icons or image assets.

| Reference | URL | What Stele takes | What Stele does not take |
|---|---|---|---|
| Savee | <https://savee.com> | Inter Variable with its exact OpenType feature settings; the tight negative-tracking type scale; tiles with 16 px radius that lift 8 px on hover with a large soft shadow; the hover-revealed pill action in the tile corner; 60 ms reveal stagger with an expo ease-out; full-pill primary buttons; nav height and page margin rules per breakpoint | The Savee name, logo, copy, imagery, brand blue as a brand colour, browser-extension or "Save" wording |
| Cosmos | <https://www.cosmos.so> | The complete semantic colour system for light and dark (warm off-white paper, warm greys, translucent borders, inverted primary buttons); the sticky floating header with a page-colour fade underneath; pill search field; segmented pill tabs; 32 px round icon buttons with a faint shadow; the card style (16 px radius, hairline border, small shadow); z-index layers; `enter` and `scale-in` keyframes | The Cosmos name, logo (the animated dot mark), copy, the proprietary Cosmos Oracle and Basis Grotesque Pro Mono font files, imagery |

Both references are monochrome products where content provides the colour. Stele's content is text (PPS attribute values), so the inspector stays almost entirely monochrome and uses colour only for state: changed, warning, critical, success.

## 2. Look and feel in words

Imagine the inspector open full screen on a 1440 px laptop during the demo.

**The page.** The background is a near-black `#141414` in the dark theme (the default), not pure black. A sticky header floats at the top. It is 56 px tall inside a 92 px band, with 32 px side padding. Behind the header the page colour fades from solid to transparent over about 110 px. Tiles scrolling under the header dissolve into the page instead of being cut by a hard line. There is no header bar colour, no bottom border and no shadow. The header simply floats.

**The header.** On the left is the wordmark: the lowercase word `stele` in Albert Sans, weight 500, 20 px, tracking -0.02 em, white. There is no logo mark. In the centre is a segmented pill: a 40 px tall capsule with a `#212020` fill and a hairline border at 12 % opacity. It holds the tabs Board, Stream, Subscribers, Persistence, Bridges and Replay. The active tab is an inverted pill: a white fill with near-black text. Inactive tabs are warm grey `#aeabab` and turn white on hover. On the right sit a 48 px pill search field with a magnifier icon and the placeholder "Filter objects, attributes, values", a connection pill (a small green dot, then "qemu-x86_64 · live", then the event rate in tabular figures), and two 32 px round icon buttons for pause and settings. The icon buttons have a faint 12 px shadow and shrink to 95 % while pressed.

**The board.** Below the header the screen title "Board" is set large and light: Albert Sans, 26 px, weight 300, tracking -2 %. Beside it, in grey, is the count "37 objects · 4 directories". Under the title is a row of filter chips: `All`, `/pps/demo/hvac`, `/pps/demo/media`, `changed < 10 s`, `nopersist`. Chips are small pills with a hairline border. The selected chip is inverted.

Then comes the board itself: a masonry grid of object tiles in four columns at 1440 px, with 16 px gaps. Each tile is a `#212020` card with a 16 px radius, a hairline border and no visible drop shadow at rest. The top line of a tile shows the object path. The directory part (`/pps/demo/hvac/`) is warm grey in 13 px DM Mono. The object name (`status`) is white in 16 px Inter, weight 500. On the right of that line is the relative time of the last change ("0.4 s ago", tabular figures, grey).

Below that, each attribute is a row. The name is in grey mono, the value is in white mono, and a small encoding badge sits at the right edge: `:n:`, `:b:`, `:json:` and so on. Badges are 18 px tall, 3 px radius, `#323131` fill, 11 px mono. Numeric attributes carry a 64 × 16 px sparkline of their last 60 values, drawn as a 1.5 px white line at 60 % opacity. A tile footer shows small counters in 12 px grey: `3 subs · 1 waiting · 12 w/s` and a `[n]` badge if the object is not persistent. Tiles are as tall as their content, which is why the grid is masonry rather than uniform rows.

**Hover and focus.** When the pointer rests on a tile, it rises 8 px over 150 ms on Savee's ease-out curve. Its border brightens to 20 % opacity and a soft, deep shadow appears under it. In the top-right corner a small pill fades in within 75 ms. It reads "Pin" and is set in 14 px Inter weight 500. Keyboard focus produces the same lift plus a 2 px white outline offset by 2 px.

**Live updates.** When a publisher writes, the changed value text flashes. Its background goes to the change colour (`#3384fc` at 24 % opacity) and fades to transparent over 450 ms. The attribute row also gets a 2 px change bar on its left edge, which stays for 1.5 s and then fades over 300 ms. The tile does not jump, reorder or resize unless an attribute is added or removed. When a waiting subscriber is woken, the small dot next to "1 waiting" emits a single expanding ring (one 1 s ping) and then rests. New tiles enter with a 200 ms blur-to-sharp fade. On first load, tiles cascade in 60 ms apart; the delay is capped at 300 ms, so the sixth tile and every later one starts together.

**The detail drawer.** Clicking a tile or pressing Enter slides a drawer in from the right. It is 480 px wide on desktop and full screen on phones. It takes 350 ms and uses the drawer curve `cubic-bezier(.32,.72,0,1)`. The drawer is a `#212020` surface with a large soft shadow and a 24 px radius on its left corners. It shows the full object as PPS text, exactly what `cat` would print, in DM Mono, with a copy button. Beneath that is an attribute table with history, the list of open file descriptors (subscribers and publishers), and the per-object event log.

**Other screens** use the same vocabulary. Stream is a dense, reverse-chronological list of events in mono. Subscribers is a table of open control blocks with state pills. Persistence is a set of large light numerals (journal size, records, last fsync, compactions) above a recovery history. Bridges shows two cards, MQTT and QPP, each with a state pill and counters. Replay has a film-strip timeline with a scrubber. Settings is a calm single-column form.

**Light theme.** Switching to light keeps every layout and turns the page into Cosmos's warm off-white paper `#f7f5f3`. Cards become `#ffffff`. Text becomes `#0d0d0d` with warm-grey secondary text `#6e6a69`. The active tab and primary buttons invert to near-black pills with white text.

**What it never does.** No gradients other than the page-colour fade under the header. No glowing blobs, no glass panels, no colourful charts, no emoji. Colour appears only when something changes or goes wrong.

## 3. Design tokens

All values in this section come from the reference CSS unless the "Source" column says **derived** or **chosen**. Section 12 has the evidence table with file URLs.

### 3.1 Colour roles: dark theme (default)

| Role | Token | Value | Source |
|---|---|---|---|
| Page background | `--bg-page` | `#141414` | Cosmos `--dark-background-primary` = `--color-gray-975` |
| Card / tile / drawer surface | `--bg-card` | `#212020` | Cosmos `--dark-background-card` = `--color-gray-950` |
| Elevated surface (badges, inputs on cards, table header) | `--bg-elevation` | `#323131` | Cosmos `--dark-background-elevation` = `--color-gray-900` |
| Toast surface | `--bg-toast` | `#242424` | Cosmos `--dark-background-toast` = `--color-gray-850` (75 % mix used on Cosmos) |
| Hover fill, subtle (rows, ghost buttons) | `--bg-hover-subtle` | `#181818` | Cosmos `--dark-hover-tertiary` |
| Hover fill, secondary buttons | `--bg-hover-secondary` | `#3e3d3d` | Cosmos `--dark-hover-secondary` |
| Scrim behind drawer and modal | `--bg-scrim` | `#0d0d0d` at 40 % | Cosmos `--color-background-scrim` (gray-1000 mixed to 40 %) |
| Text primary | `--text-primary` | `#ffffff` | Cosmos `--dark-text-primary` |
| Text secondary | `--text-secondary` | `#aeabab` | Cosmos `--dark-text-secondary` = warm-gray-dark-400 |
| Text tertiary | `--text-tertiary` | `#918f8f` | Cosmos `--dark-text-tertiary` = warm-gray-dark-600 |
| Text quaternary (decorative only) | `--text-quaternary` | `#434242` | Cosmos `--dark-text-quaternary` |
| Text disabled | `--text-disabled` | `#3a3838` | Cosmos `--dark-text-disabled` |
| Text on inverted fills | `--text-inverted` | `#0d0d0d` | Cosmos `--dark-text-inverted` = gray-1000 |
| Border, hairline | `--border-primary` | `#f7f5f3` at 12 % (`#f7f5f31f`) | Cosmos `--dark-border-primary` |
| Border, hover | `--border-hover` | `#f8f5f2` at 20 % (`#f8f5f233`) | Cosmos `--dark-hover-border` |
| Border, active / focus ring | `--border-active` | `#ffffff` | Cosmos `--dark-border-active` |
| Primary button fill | `--button-primary` | `#ffffff` | Cosmos `--dark-button-primary` |
| Primary button hover | `--button-primary-hover` | `#e8e6e4` | Cosmos `--dark-hover-primary` |
| Secondary button fill | `--button-secondary` | `#323131` | Cosmos `--dark-button-secondary` |
| Accent fill (rare: badge counts, recording dot) | `--accent` | `#1437ff` | Cosmos `--dark-button-accent` / `--dark-background-badge` |
| Accent hover | `--accent-hover` | `#1434e8` | Cosmos `--dark-hover-accent` |
| Link and change indicator | `--change` | `#3384fc` | Cosmos `--dark-text-link`; **chosen** as the change colour because the accent fill fails 3:1 on cards (section 7) |
| Success | `--success` | `#00af5d` | Cosmos `--color-green-400` (`--color-text-success`) |
| Warning | `--warning` | `#cf9200` | Cosmos `--dark-text-warning` = amber-400 |
| Critical | `--critical` | `#ef7759` | Cosmos `--dark-text-critical` = orange-400 |
| Selection | `--selection-bg` | `#ffffff` (inverted) | Cosmos `::selection{background-color:var(--background-color-inverted)}` |

### 3.2 Colour roles: light theme

| Role | Token | Value | Source |
|---|---|---|---|
| Page background (paper) | `--bg-page` | `#f7f5f3` | Cosmos `--light-background-paper`, also `<meta name="theme-color" content="#f7f5f3">` |
| Card / tile / drawer surface | `--bg-card` | `#ffffff` | Cosmos `--light-background-card` |
| Elevated surface | `--bg-elevation` | `#f2f1f0` | Cosmos `--light-background-elevation` = gray-100 |
| Light elevation (icon buttons) | `--bg-light-elevation` | `#fcfbfa` | Cosmos `--light-background-light-elevation` = gray-50 |
| Toast surface | `--bg-toast` | `#ffffff` | Cosmos `--light-background-toast` (75 % mix used on Cosmos) |
| Hover fill, subtle | `--bg-hover-subtle` | `#f9f8f8` | Cosmos `--light-hover-tertiary` |
| Hover fill, secondary | `--bg-hover-secondary` | `#e8e6e4` | Cosmos `--light-hover-secondary` |
| Text primary | `--text-primary` | `#0d0d0d` | Cosmos `--light-text-primary` = gray-1000 |
| Text secondary | `--text-secondary` | `#6e6a69` | Cosmos `--light-text-secondary` = warm-gray-light-600 |
| Text tertiary (non-informational only) | `--text-tertiary` | `#9a9796` | Cosmos `--light-text-tertiary`; fails 4.5:1, see section 7 |
| Text quaternary / disabled | `--text-quaternary` | `#d0cdcd` | Cosmos `--light-text-quaternary`, `--light-text-disabled` |
| Text on inverted fills | `--text-inverted` | `#ffffff` | Cosmos `--light-text-inverted` |
| Border, hairline | `--border-primary` | `#0d0d0d` at 12 % | Cosmos `--light-border-primary` (oklch mix 12 %); hex approximation `#0d0d0d1f` is **derived** |
| Border, hover | `--border-hover` | `#5c57542e` | Cosmos `--light-hover-border` |
| Border, active / focus ring | `--border-active` | `#0d0d0d` | Cosmos `--light-border-active` |
| Primary button fill | `--button-primary` | `#0d0d0d` | Cosmos `--light-button-primary` |
| Primary button hover | `--button-primary-hover` | `#232323` | Cosmos `--light-hover-primary` |
| Secondary button fill | `--button-secondary` | `#f2f1f0` | Cosmos `--light-button-secondary` |
| Accent fill | `--accent` | `#0700ff` | Cosmos `--light-button-accent` = blue-600 |
| Accent hover | `--accent-hover` | `#1f18fe` | Cosmos `--light-hover-accent` |
| Link and change indicator | `--change` | `#0700ff` | Cosmos `--light-text-link` |
| Success (text) | `--success` | `#007a3b` | Cosmos `--color-green-600`; **chosen** over green-400 `#00af5d`, which fails on white |
| Warning | `--warning` | `#956400` | Cosmos `--light-text-warning` = amber-600 |
| Critical | `--critical` | `#bd3c1f` | Cosmos `--light-text-critical` = orange-600 |

### 3.3 Typography

| Role | Family | Licence | Why |
|---|---|---|---|
| UI text (`--font-ui`) | **Inter** (Inter Variable 4.x, axes `opsz` 14-32, `wght` 100-900) | SIL OFL 1.1 | Savee's `saveeFont` *is* Inter Variable 4.001 (name table read from the served woff2). Exact match, free. |
| Display (`--font-display`) | **Albert Sans** (variable, `wght` 100-900) | SIL OFL 1.1 | Free substitute for **Cosmos Oracle** (a custom cut of ABC Oracle by Dinamo Typefaces; proprietary, the font's own licence string forbids redistribution). Closest metric match among the OFL fonts tested that also has the light weights (300/350) Cosmos uses for headings. |
| Mono (`--font-mono`) | **DM Mono** (static 300/400/500) | SIL OFL 1.1 | Free substitute for **Basis Grotesque Pro Mono** (Colophon Foundry, commercial). DM Mono is by the same foundry. Its x-height (0.496 em) and advance (0.600 em) match Basis Mono (0.496 em, 0.6016 em) almost exactly. |

Metric comparison (values per em, default instance, measured with fontTools; evidence in section 12):

| Font | x-height | cap height | x / cap | a-z advance sum | Weights |
|---|---|---|---|---|---|
| Cosmos Oracle (reference) | 0.507 | 0.700 | 0.724 | 13.617 | 300-900 |
| Instrument Sans | 0.510 | 0.720 | 0.708 | 13.647 | 400-700 only |
| **Albert Sans (chosen)** | 0.500 | 0.700 | 0.714 | 13.386 | 100-900 |
| Public Sans | 0.517 | 0.723 | 0.715 | 13.336 | 100-900 |
| Host Grotesk | 0.496 | 0.700 | 0.709 | 13.544 | 300-800 |
| Geist | 0.530 | 0.710 | 0.746 | 13.880 | 100-900 |
| Inter | 0.546 | 0.728 | 0.750 | 13.945 | 100-900 |

Instrument Sans is metrically the closest, but its lightest weight is 400. Cosmos sets `heading-large` and `body-large` display text at weight 300, so Albert Sans wins on overall fidelity. This is a metric judgement, not a side-by-side visual review; a visual check is listed as an open item in section 11.

Feature settings (extracted from Savee `body,html`): `font-feature-settings: "liga" 1, "calt" 1, "cv01" 1, "ss07" 1`. In Inter, `cv01` is "Alternate one" and `ss07` is "Square punctuation" (feature names read from the font). Stele adds `"tnum" 1` (tabular figures) on every numeric cell, counter and timestamp. This is **chosen** so that live numbers do not jitter.

Type scale. UI sizes come from Savee's `--text-*` tokens; display sizes come from Cosmos's `--text-heading*` and `--text-display*`.

| Token | Family | Size | Line height | Tracking | Weight | Use | Source |
|---|---|---|---|---|---|---|---|
| `--type-caption` | Inter | 12 px | 1.17 | -0.02 em | 400 | chip counts, footers | Cosmos `--text-caption` |
| `--type-xs` | Inter | 13 px | 19 / 13 | +0.13 px | 400 | timestamps, hints | Savee `--text-xs` |
| `--type-sm` | Inter | 14 px | 20 / 14 | -0.28 px | 400 / 500 | body, buttons, tabs | Savee `.type-small` |
| `--type-base` | Inter | 16 px | 22 / 16 | -0.16 px | 500 | tile object name, drawer labels | Savee `--text-base` |
| `--type-xl` | Inter | 18 px | 24 / 18 | -0.27 px | 500 | section headings in drawer | Savee `--text-xl` |
| `--type-2xl` | Inter | 21 px | 27 / 21 | -0.63 px | 500 | dialog titles | Savee `--text-2xl` |
| `--type-heading` | Albert Sans | 20 px | 1.15 | -0.02 em | 400 | card titles on Persistence and Bridges | Cosmos `--text-heading-medium` |
| `--type-heading-lg` | Albert Sans | 26 px | 1.15 | -2 % | 300 | screen titles | Cosmos `--text-heading-large` |
| `--type-display` | Albert Sans | 32 px | 1.1 | -3 % | 300 | big numerals (Persistence) | Cosmos `--text-display` |
| `--type-display-lg` | Albert Sans | 48 px | 1.0 | -3 % | 300 | empty-state numerals | Cosmos `--text-display-large` |
| `--type-mono` | DM Mono | 13 px | 1.5 | 0 | 400 | attribute names and values | **chosen** (mono line height for readability) |
| `--type-mono-sm` | DM Mono | 11 px | 1.45 | 0 | 400 | encoding badges | **chosen** |

### 3.4 Spacing

Base unit 4 px (`--spacing: .25rem` in both references).

| Token | Value | Typical use |
|---|---|---|
| `--space-1` | 4 px | icon-to-text gap in chips |
| `--space-2` | 8 px | row padding in dense tables |
| `--space-3` | 12 px | grid gap below 600 px (Savee `max-sm:gap-3`), tile inner padding on phones |
| `--space-4` | 16 px | grid gap (Savee `gap-4`), tile padding |
| `--space-5` | 20 px | primary button horizontal padding (Cosmos `px-5`) |
| `--space-6` | 24 px | section gap, drawer padding |
| `--space-8` | 32 px | header side padding (Cosmos `--nav-padding-horizontal`) |
| `--space-10` | 40 px | large button horizontal padding (Savee `px-10`) |
| `--space-12` | 48 px | screen title to content |
| `--space-16` | 64 px | empty-state vertical padding |

Page margin follows Savee's rule `--page-margin: round(nav-height / 3, 1px)`. With Savee's nav heights this gives 33 px (≥1600 px), 27 px (≤1599), 21 px (≤1024) and 22 px (≤599, set explicitly). Stele uses a fixed 56 px header (Cosmos), so it adopts the margins only: 32 px at ≥1600 px (rounded to the 4 px grid), 28 px for 1025-1599, 20 px for 600-1024 and 16 px below 600. The rounding to the 4 px grid is **derived**.

### 3.5 Radius

| Token | Value | Use | Source |
|---|---|---|---|
| `--radius-element` | 3 px | encoding badges, kbd hints | Cosmos `--radius-element: .1875rem` |
| `--radius-sm` | 6 px | sparkline frame, small inputs | Savee `--grid-corner-radius` default 6 px |
| `--radius-xl` | 12 px | tiles below 600 px, toasts, menus | both `--radius-xl: .75rem`; Savee tiles `max-sm:rounded-xl` |
| `--radius-2xl` | 16 px | tiles, cards | both `--radius-2xl: 1rem`; Savee tile `rounded-2xl`; Cosmos card `rounded-2xl` |
| `--radius-3xl` | 24 px | drawer leading corners, modal | both `--radius-3xl: 1.5rem` |
| `--radius-4xl` | 32 px | large empty-state panel | Savee `rounded-4xl` cards |
| `--radius-pill` | 9999 px | buttons, chips, tabs, search, status pills | Savee `rounded-full` (3.4e38 px), Cosmos `rounded-full` (2147483647 px) |

Savee adds `corner-shape: superellipse(1.5)` to its rounded cards; Cosmos uses `[corner-shape:squircle]` on one element. Stele adds `corner-shape: superellipse(1.5)` as a progressive enhancement. Browsers without support ignore it.

### 3.6 Shadow and elevation

| Token | Value | Use | Source |
|---|---|---|---|
| `--shadow-small` | `0 1px 8px 0 #0000000d` | cards at rest (light theme) | Cosmos `.shadow-small` |
| `--shadow-medium` | `0 2px 12px 0 #00000005, 0 4px 16px 0 #0000001a` | menus, popovers | Cosmos `.shadow-medium` |
| `--shadow-large` | `0 6px 44px 0 #00000026, 0 4px 8px 0 #00000008` | drawer, modal, toast | Cosmos `.shadow-large` |
| `--shadow-lift` | `0 20px 25px -5px #0000001a, 0 8px 10px -6px #0000001a` | tile hover and focus | Savee `hover:shadow-xl` |
| `--shadow-icon` | `0 3px 12px 0 rgba(0,0,0,.05)` | round icon buttons | Cosmos icon button `shadow-[0_3px_12px_0_rgba(0,0,0,0.05)]` |
| `--shadow-lift-dark` | `0 24px 80px #0000008c` | tile hover in dark theme | Savee `0 24px 80px #0000008c` (present in CSS; its usage element was not identified); **chosen** because 10 % black shadows are invisible on `#141414` |

Elevation order: page → card (border only in dark; `--shadow-small` in light) → lifted tile → menu/popover (`--shadow-medium`) → drawer/modal/toast (`--shadow-large`).

### 3.7 Motion

| Token | Value | Source |
|---|---|---|
| `--ease-out` | `cubic-bezier(.25,.25,0,1)` | Savee `--ease-out` |
| `--ease-out-expo` | `cubic-bezier(.16,1,.3,1)` | Savee `--ease-out-expo`; same curve in Cosmos `--animate-canvas-enter` |
| `--ease-out-quint` | `cubic-bezier(.22,1,.36,1)` | Cosmos `--ease-out-quint`; also in Savee CSS |
| `--ease-in-out` | `cubic-bezier(.3,0,0,1)` | Savee `--ease-in-out` |
| `--ease-standard` | `cubic-bezier(.4,0,.2,1)` | `--default-transition-timing-function` in both |
| `--ease-drawer` | `cubic-bezier(.32,.72,0,1)` | most frequent curve in Savee CSS (5 uses), also in Cosmos; its use for drawers is **derived** |
| `--ease-pop` | `cubic-bezier(.34,1.56,.64,1)` | Savee (overshoot) |
| `--dur-instant` | 75 ms | Savee tile pill `duration-75` |
| `--dur-fast` | 150 ms | `--default-transition-duration: .15s` in both; Savee tile lift |
| `--dur-over` | 180 ms | Savee `--transition-duration-over` (buttons, links) |
| `--dur-enter` | 200 ms | Cosmos `--animate-enter`, `--animate-scale-in` |
| `--dur-over-long` | 300 ms | Savee `--transition-duration-over-long` |
| `--dur-slide` | 350 ms | Savee `--transition-duration-slide` |
| `--dur-zoom` | 400 ms | Cosmos card image zoom `duration-400` |
| `--dur-flash` | 450 ms | Savee image fade `transition-duration:450ms` |
| `--dur-reveal` | 700 ms | Savee reveal `duration-700 ease-out-expo` |
| `--stagger` | 60 ms per item, cap 300 ms | Savee inline delays 0/60/120/180/240/300 ms (observed); the cap is **derived** from the largest observed delay |

### 3.8 Z-index (extracted from Cosmos)

| Token | Value | Use |
|---|---|---|
| `--z-base` | 0 | content |
| `--z-elevated` | 100 | lifted tile |
| `--z-sticky` | 200 | header |
| `--z-overlay` | 300 | scrim |
| `--z-popover` | 400 | menus, filter popovers |
| `--z-modal` | 500 | drawer, dialogs |
| `--z-tooltip` | 600 | tooltips |
| `--z-toast` | 650 | toasts (**chosen**, between tooltip and drag) |
| `--z-drag` | 700 | dragging scrubber handle |
| `--z-max` | 9999 | focus-trap sentinels only |

### 3.9 Breakpoints

| Name | Range | Board columns | Grid gap | Source |
|---|---|---|---|---|
| `xs` | < 600 px | 1 | 12 px | Savee `max-width:599px` |
| `sm` | 600-979 px | 2 | 16 px | Savee `min-width:600px`, `max-width:979px` |
| `md` | 980-1279 px | 3 | 16 px | Savee `min-width:980px`; Cosmos `80rem` = 1280 |
| `lg` | 1280-1599 px | 4 | 16 px | Savee `max-width:1599px` |
| `xl` | 1600-2199 px | 5 | 16 px | Savee `min-width:1600px`, `grid-cols-5` on the home grid |
| `2xl` | ≥ 2200 px | 6 | 16 px | Savee `min-width:2200px` |

Column counts are **derived**. Savee's home page uses 5 columns, then 4, then 2 for image tiles. Stele's tiles are text-dense, so they need more width per tile.

## 4. Component specifications

State names used everywhere below: **default**, **hover** (pointer only, inside `@media (hover:hover)` as both references do), **active** (pressed), **focus-visible**, **disabled**, **loading**. Transitions use `--dur-over` and `--ease-out` unless a row says otherwise.

### 4.1 Buttons

All buttons are pills (`--radius-pill`), set in Inter 14 px weight 500 with tracking -0.01 em (Savee `tracking-[-0.01em]`), `white-space: nowrap`, with a minimum 40 px height and a minimum 44 × 44 px hit area.

| Variant | Size | Default | Hover | Active | Focus-visible | Disabled | Loading |
|---|---|---|---|---|---|---|---|
| Primary | h 40 px, px 20 px (Cosmos `h-10 px-5`); large: py 20 px px 40 px (Savee `px-10 py-5`) | fill `--button-primary`, text `--text-inverted`, 1 px transparent border | fill `--button-primary-hover` (Cosmos); in-app equivalent of Savee's `bg-primary/80` | `scale: .97` for 100 ms | 2 px solid `--border-active` outline, 2 px offset (Savee `outline-2 outline-offset-2`) | fill `--bg-elevation`, text `--text-tertiary`, `cursor: default` (Cosmos `disabled:bg-elevation disabled:text-tertiary`) | label kept, replaced by a 14 px spinner (1 s linear `spin`), `aria-busy="true"`, pointer events off (Savee `aria-busy:pointer-events-none`) |
| Secondary | h 40 px, px 20 px | fill `--button-secondary`, text `--text-primary` | fill `--bg-hover-secondary` | `scale: .97` | as primary | opacity .6 (Savee `aria-disabled:opacity-60`) | as primary |
| Ghost | h 48 px, px 24 px (Cosmos `h-12 px-6`) | transparent, text `--text-secondary` | text `--text-primary`, background stays transparent (Cosmos `hover:bg-transparent hover:text-primary`) | text `--text-primary` | as primary | text `--text-disabled` | spinner |
| Accent (one per screen at most, for "Start recording") | h 40 px | fill `--accent`, text `#ffffff` | fill `--accent-hover` | `scale: .97` | as primary | opacity .6 | spinner |
| Icon | 32 × 32 px circle (Cosmos `size-8`), 16 px icon, invisible 44 px hit area via a pseudo-element (Savee `before:min-h-10 before:min-w-10`) | fill `--bg-light-elevation` (light) / `--bg-card` (dark), 1 px `--border-primary`, `--shadow-icon` | fill `--bg-hover-subtle` (Cosmos `hover:bg-hover-tertiary`) | `scale: .95` (Cosmos `active:scale-95`), transition `transform, background-color` 150 ms | 2 px outline as primary | opacity .6 | icon swaps to spinner |
| Text link | inline | text `--change`, no underline | underline 1 px, offset 3 px | text `--text-primary` | outline as primary | n/a | n/a |

There are no rectangular buttons, because both references use pills throughout.

### 4.2 Search, inputs and filter chips

**Search field (header).** Pill, h 48 px (Cosmos `h-12`), padding left 12 px, right 6 px (Cosmos `pl-3 pr-1.5`), gap 8 px, 1 px `--border-primary`, fill `--bg-card`. Leading 20 px magnifier icon in `--text-tertiary`. The placeholder is in `--text-tertiary` in dark mode and `--text-secondary` in light mode, because light tertiary fails contrast. There is a trailing `/` keycap hint in an `--radius-element` badge.

| State | Treatment |
|---|---|
| hover | border `--border-hover` |
| focus-visible | border `--border-active`, keycap hint hidden, width grows from 320 px to 420 px over `--dur-over-long` `--ease-out-quint` (≥ 980 px only) |
| disabled (disconnected and no data) | text `--text-disabled`, placeholder "No data yet" |
| loading (query over 50 000 events) | trailing 14 px spinner |

The search syntax is free text over path, attribute name and value, plus prefixes `path:`, `attr:`, `enc:` and `changed:<10s`. The syntax is owned by [INSPECTOR-UI.md](INSPECTOR-UI.md).

**Text input / select (Settings).** h 40 px, `--radius-xl`, 1 px `--border-primary`, fill `--bg-card`, 12 px horizontal padding, label above in `--type-sm` weight 500, help text below in `--type-xs` `--text-secondary`. The error state is a `--critical` border plus error text with an icon; colour is never the only signal.

**Filter chip.** Pill, h 32 px, px 12 px, `--type-sm`, 1 px `--border-primary`, transparent fill, text `--text-secondary`.

| State | Treatment |
|---|---|
| hover | text `--text-primary`, border `--border-hover` |
| selected | fill `--button-primary`, text `--text-inverted` (the Cosmos active-tab pattern) |
| focus-visible | 2 px outline |
| disabled | text `--text-disabled` |
| entering (a new directory chip appears) | `chip-in` keyframe: from `translateY(10px) scale(.9)`, opacity 0, 200 ms `--ease-out-expo` (Savee `@keyframes chip-in`) |
| removing | `field-dot-out`-style collapse: width to 0, scale .3, opacity 0 over 200 ms (Savee `@keyframes field-dot-out`) |

**Segmented tabs (header).** A container pill, h 40 px, padding 4 px, fill `--bg-card`, border `--border-primary`. Each tab is a pill with py 10 px (Cosmos `py-2.5`), px 14 px, `--type-sm` weight 500. The active tab has fill `--button-primary` and text `--text-inverted` (Cosmos `data-active:text-inverted`). The active indicator slides between tabs: `transform` over 300 ms `--ease-out-quint`. Inactive hover uses text `--text-primary`. Keyboard handling follows the ARIA tabs pattern (section 7).

### 4.3 Object tile (Board)

```
+------------------------------------------------------+   radius 16, border 1px --border-primary
| /pps/demo/hvac/                         0.4 s ago    |   dir: DM Mono 13 --text-tertiary; time: Inter 13 tnum --text-secondary
| status                                   [Pin]       |   name: Inter 16/500 --text-primary; Pin pill on hover only
|------------------------------------------------------|   (no divider line drawn; 12 px gap)
| temp_c        21.5          /\/\_/\      :n:         |   name mono 13 --text-secondary; value mono 13 --text-primary
| setpoint_c    22.0                       :n:         |   sparkline 64x16, stroke 1.5 --text-primary @60%
| fan           2                          :n:         |
| mode          auto                       ::          |   badge: 18 h, radius 3, --bg-elevation, DM Mono 11
| ac            true                       :b:         |
|                                                      |
| 3 subs · 1 waiting (o) · 12 w/s           [n]        |   footer Inter 12 tnum --text-secondary; [n] = nopersist badge
+------------------------------------------------------+
```

| Element | Spec |
|---|---|
| Container | fill `--bg-card`, border 1 px `--border-primary`, `--radius-2xl` (12 px below 600 px), padding 16 px (12 px below 600 px), light theme adds `--shadow-small` |
| Path line | the directory and the object name are separate spans. The full path also goes in `title` and `aria-label`. Long directories are truncated in the middle with an ellipsis, keeping the last segment |
| Attribute rows | CSS grid `minmax(96px, 38%) 1fr auto auto` (name, value, sparkline, badge), row height 22 px, values clamp at 3 lines (`-webkit-line-clamp: 3`) with "more" in the drawer; values over 256 bytes show a `256 B+` hint |
| Encoding badge | text is the literal encoding between colons (`::`, `:n:`, `:b:`, `:c:`, `:b64:`, `:json:`, or custom). Custom encodings are shown verbatim, truncated to 10 chars |
| Qualifier | an attribute with `[n]` shows a dotted 1 px underline on its name, and its tooltip reads "Not persistent" |
| Sparkline | only for attributes whose encoding is `:n:` and whose last value parses as a finite number; last 60 values; no axes; drawn as inline SVG |
| Footer | subscriber count, waiting count with the wake dot, writes per second (last 5 s), and the `[n]` badge if the object is non-persistent |
| Max attributes shown | 12. The remainder collapses to a "+ 7 more" ghost row, which opens the drawer |

| State | Treatment |
|---|---|
| default | as above |
| hover | `translate: 0 -8px` (Savee `hover:-translate-y-2`), shadow `--shadow-lift` (light) / `--shadow-lift-dark` (dark), border `--border-hover`, transition `translate, box-shadow` `--dur-fast` `--ease-out`; "Pin" pill fades in within `--dur-instant` |
| active (pointer down) | `translate: 0 -6px`, no extra shadow |
| focus-visible | same lift as hover, plus 2 px `--border-active` outline at 2 px offset; the Pin pill is visible (Savee shows its pill on `group-focus-visible`) |
| selected (drawer open for it) | outline 1 px `--border-active`, no lift |
| pinned | moves to the "Pinned" lane at the top of the board; a small pin glyph appears before the name |
| stale (no change for 10 min; configurable) | name `--text-secondary`, values `--text-secondary` |
| deleted (`-@name` seen) | strike-through on the name, opacity .5, removed after 3 s with the `scale-in` keyframe reversed (200 ms) |
| truncated (`#@name`) | attribute rows animate out (row height to 0, 200 ms), a caption "truncated 0.2 s ago" shows for 3 s |
| loading (object known, attributes not yet seen) | 3 skeleton rows (section 4.9) |
| error (event parse error for this object) | caption in `--critical`: "1 event could not be decoded", with a link to Stream filtered by this path |

**Pin pill** (Savee hover "Save" pill pattern, Stele wording): `position: absolute; top: 12px; right: 12px`, pill, `px 14px py 6px` (Savee `px-3.5 py-1.5`), `--type-sm` weight 500, fill `--bg-page`, text `--text-primary`, shadow `--shadow-medium`, opacity 0 → 1 over 75 ms. It is a real `<button>` with `aria-label="Pin /pps/demo/hvac/status"`.

### 4.4 Board grid (masonry)

| Rule | Value |
|---|---|
| Columns | per section 3.9 (1/2/3/4/5/6) |
| Gap | 16 px; 12 px below 600 px |
| Implementation | CSS grid with `grid-template-columns: repeat(var(--cols), minmax(0, 1fr))`, `grid-auto-rows: 4px`, `align-items: start`. Each tile gets `grid-row-end: span N`, where N = `ceil((height + gap) / (4 + gap))`, measured with `ResizeObserver` |
| Order | lanes: Pinned, then Recently changed (when the "changed" chip is on), then path order (directory, then name). Tiles do not reorder on value changes; only additions and removals reflow |
| Reflow animation | FLIP: measure, apply, animate `transform` over `--dur-over-long` `--ease-out-quint`; disabled under reduced motion |
| Max width | none (both references are edge to edge), with page margins per 3.4 |
| Virtualisation | above 300 tiles, tiles outside 2 viewports are replaced by fixed-height placeholders |

Native CSS masonry (`grid-template-rows: masonry`) is not used because browser support is experimental. Neither reference home page uses masonry markup; Savee uses fixed-height rows of variable-width tiles. The masonry layout is therefore **derived**, from the column/gap rules and from how a variable-height text tile must pack.

### 4.5 Object detail drawer

| Element | Spec |
|---|---|
| Container | right-side drawer, width 480 px (≥ 980 px), 420 px (600-979 px), 100 vw × 100 dvh below 600 px; fill `--bg-card`; `--radius-3xl` on the leading corners; `--shadow-large`; scrim `--bg-scrim` |
| Enter / exit | `translate: 100% 0` → `0`, `--dur-slide` `--ease-drawer`; scrim opacity 0 → 1 over `--dur-enter`; exit is 250 ms (**chosen**, shorter than enter) |
| Header | path (directory in mono tertiary, name in `--type-xl`), close icon button, a copy-path icon button, and a "Copy as PPS text" secondary button |
| Section: PPS text | a `<pre>` in DM Mono 13 / 1.5 with exactly the text a full-mode `read()` would return, e.g. `@status` followed by the attribute lines in Stele's order, plus `[n]` qualifiers where set |
| Section: attributes | table columns Name, Value, Encoding, Qualifiers, Changed, Writes; the sort is stable; click a row to expand a history list (last 60 values with timestamps) |
| Section: open descriptors | rows per OCB: pid, client priority, mode (`full`, `delta`, `full+wait`, `delta+wait`), filter text, backlog bytes, state pill (Idle / Pending / Waiting / Purged) |
| Section: event log | last 200 events for this object, newest first, same row style as Stream |
| Keyboard | focus trapped; `Esc` closes; `[` and `]` move to the previous or next tile in board order |

### 4.6 Status pill

h 24 px, px 10 px, pill, `--type-caption` weight 500, 1 px border `--border-primary`, leading 6 px dot.

| Meaning | Dot colour | Label example |
|---|---|---|
| live / connected / idle-ok | `--success` | `live`, `connected`, `idle` |
| waiting (parked `?wait` reader) | `--change` | `waiting` |
| pending (unread data) | `--text-primary` | `pending` |
| backoff / degraded / purged | `--warning` | `backoff 8 s`, `purged` |
| error / disconnected | `--critical` | `no events 12 s` |

The label always carries the meaning; the dot only reinforces it.

### 4.7 Live-update animations

| Name | Trigger | Animation | Reduced motion |
|---|---|---|---|
| Value flash | attribute value changed | value `background-color` from `color-mix(in srgb, var(--change) 24%, transparent)` to transparent over `--dur-flash` `--ease-out`; text stays put | no flash; a 2 px change bar appears for 1.5 s |
| Delta bar | attribute changed | 2 px left bar in `--change`, held 1.5 s, then opacity → 0 over `--dur-over-long` | bar held 1.5 s, no fade (hard off) |
| Attribute added | new attribute in a delta | row height 0 → 22 px plus `title-in` (from `translateY(4px)`, opacity 0) over `--dur-enter` `--ease-out-expo` (Savee `@keyframes title-in`) | appears instantly |
| Attribute deleted | `-name` delta | text strike-through for 600 ms, then the row collapses over `--dur-enter` | strike-through 600 ms, then removed |
| Subscriber wake pulse | `wk` (wake) event for a waiting OCB on this object | a ring around the 6 px dot: `scale 1 → 2`, opacity 1 → 0, once, 1 s `cubic-bezier(0,0,.2,1)` (the `ping` keyframe in both references, run once) | the dot fills solid for 300 ms |
| Tile enter | object first seen | `enter` keyframe: opacity 0 + `blur(2px)` → opacity 1, `--dur-enter` (Cosmos `@keyframes enter`) | opacity only, 0 ms |
| Initial cascade | first paint of the board | translate from `0 40px`, opacity 0 → 1, `--dur-reveal` `--ease-out-expo`, `--stagger` 60 ms, cap 300 ms (Savee reveal pattern) | none |
| Burst limiter | more than 20 changes per second on one tile | flashes coalesce: at most one flash per attribute per 250 ms; the tile footer shows "high rate" | same |

### 4.8 Toasts

Bottom-centre stack, max 3 visible, 360 px wide (full width minus 32 px below 600 px), `--radius-xl`, fill `--bg-toast`, `--shadow-large`, padding 12 px 16 px, `--type-sm`. Enter: `scale-in` (`scale .95 → 1`, opacity 0 → 1) over `--dur-enter`. Exit: opacity → 0 over 150 ms. Auto-dismiss after 4 s; error toasts persist until dismissed. Each toast has an icon (info, success, warning, critical), a text, an optional action (a ghost button) and a close icon button. Toasts are announced through `role="status"`, and errors through `role="alert"`.

### 4.9 Empty, loading and skeleton states

| State | Look |
|---|---|
| Empty (connected, zero objects) | centred panel, `--radius-4xl`, dashed 1 px `--border-primary`, 64 px padding; a large `0` in `--type-display-lg`, the line "No PPS objects yet", and a mono command hint: `echo "hello::world" >> /pps/demo/hello` with a copy icon button |
| Not connected | the same panel, with the line "Waiting for events on udp://0.0.0.0:5599" and a secondary button "Open settings" |
| Skeleton tile | the tile container with 3 bars (h 10 px, `--radius-element`, fill `--bg-elevation`) at 40 %, 70 % and 55 % width; shimmer is a `background-position` sweep 1.5 s linear infinite, at most 8 % lightness difference (Cosmos `shimmer-sweep` pattern); reduced motion uses a static fill |
| Skeleton table row | 3 bars per row, same treatment |
| Spinner | 14 px or 20 px ring, 1.5 px stroke, `spin 1s linear infinite` (both references define `--animate-spin`) |
| Loading dots (Replay file parsing) | three 4 px dots using the Cosmos `dot-wave-1/2/3` keyframe timing |

### 4.10 Error states

| Error | Where | Look |
|---|---|---|
| No events for more than 5 s while connected | header connection pill | pill turns to the `--warning` dot with "quiet 5 s"; at 30 s it shows `--critical` and "no events 30 s" |
| Sequence gap (lost datagrams) | Stream and header | a gap row in Stream: "312 events lost (seq 10442-10753)" in `--warning`; a counter in Settings |
| Inspector server down (SSE closed) | full-width banner under the header | `--bg-elevation` banner, `--critical` icon, "Lost connection to stele-inspect server. Retrying in 4 s." with "Retry now" |
| Malformed event | Stream | row in `--critical` with the raw datagram (first 200 bytes) shown in mono |
| Recording file invalid | Replay | inline panel with the parser error and the line number |

### 4.11 Tooltips

Delay 500 ms in, 0 ms out; `--radius-xl`; fill `--button-primary` with text `--text-inverted` (inverted, as Cosmos inverts selection); `--type-caption`; max width 280 px; 8 px offset; a `scale-in` 150 ms entrance. Tooltips are attached with `aria-describedby`, never used for essential information, and also shown on keyboard focus.

### 4.12 Context menu

Opened by right-click or `Shift+F10` on a tile, row or event. Min width 220 px, `--radius-xl`, fill `--bg-card`, 1 px `--border-primary`, `--shadow-medium`, padding 4 px. Items are 36 px tall with 12 px padding, `--type-sm`, `--radius-sm`, and a hover fill of `--bg-hover-secondary`. Items: Pin / Unpin, Open details, Copy path, Copy as PPS text, Copy `cat` command (`cat /pps/demo/hvac/status?wait,delta`), Filter Stream to this object, and Hide directory. Destructive actions do not exist, because the inspector is read-only. Arrow keys move, Enter activates, Esc closes, and the type-ahead jumps by first letter.

### 4.13 Tables (Subscribers, Persistence history, Bridges counters)

Row height 40 px, header row in `--type-caption` uppercase-free and weight 500 in `--text-secondary`, row text `--type-sm`, numeric cells right-aligned and tabular, 1 px `--border-primary` between rows, hover fill `--bg-hover-subtle`. Sticky header under the app header (`top: 92px`). Sorting is through header buttons with `aria-sort`.

### 4.14 Timeline and scrubber (Stream, Replay)

Track h 40 px, `--radius-pill`, fill `--bg-card`, border `--border-primary`. Events are 1 px ticks (2 px for writes with more than 4 attributes) in `--text-secondary`; selected events are ticks in `--change`. The playhead is a 2 px `--text-primary` line with a 14 px round handle that has `--shadow-icon`. While dragging, the handle scales to 1.15 over 150 ms (`--z-drag`). Time labels are `--type-caption` tnum. Keyboard: Left/Right step one event; Shift+Left/Right step one second; Home/End jump to the ends.

## 5. Screens

All screens share the header from section 2, page margins from section 3.4 and the title row (`--type-heading-lg` title, a secondary count next to it, a chip row below).

```mermaid
flowchart LR
  Start(["Open http://127.0.0.1:8088"]) --> Conn{"Events arriving?"}
  Conn -- "no" --> Empty["Board: not-connected empty state"]
  Empty --> Settings["Settings"]
  Settings --> Conn
  Conn -- "yes" --> Board["Board"]
  Board -- "click tile / Enter" --> Drawer["Object detail drawer"]
  Drawer -- "Esc" --> Board
  Board -- "tab 2" --> Stream["Stream"]
  Board -- "tab 3" --> Subs["Subscribers"]
  Board -- "tab 4" --> Persist["Persistence"]
  Board -- "tab 5" --> Bridges["Bridges"]
  Board -- "tab 6" --> Replay["Replay"]
  Stream -- "click event path" --> Drawer
  Subs -- "click object path" --> Drawer
  Replay -- "load .stelerec" --> ReplayView["Replay with timeline"]
```

### 5.1 Board (live view of /pps objects): `#/board`

```
+--------------------------------------------------------------------------------------------------+
| stele        ( Board | Stream | Subscribers | Persistence | Bridges | Replay )   ( / Filter...  )  |
|                                                                   (o live qemu · 214 ev/s) (||)(*)|
|                                                                                                  |
| Board   37 objects · 4 directories                                                               |
| (All) (/pps/demo/hvac) (/pps/demo/media) (/pps/demo/gauge) (changed < 10 s) (nopersist)          |
|                                                                                                  |
| PINNED                                                                                           |
| +--------------------+ +--------------------+                                                    |
| | /pps/demo/gauge/   | | /pps/demo/hvac/    |                                                    |
| | speed      0.01 s  | | control     4.2 s  |                                                    |
| | kph  88.4 /\/ :n:  | | setpoint 22.0 :n:  |                                                    |
| | 1 sub · 1 waiting  | | 1 sub              |                                                    |
| +--------------------+ +--------------------+                                                    |
|                                                                                                  |
| +--------------------+ +--------------------+ +--------------------+ +--------------------+      |
| | /pps/demo/hvac/    | | /pps/demo/media/   | | /pps/demo/flood/   | | /pps/demo/hvac/    |      |
| | status    0.4 s    | | PlayCurrent 0.2 s  | | bulk       0.00 s  | | zone2     12 s     |      |
| | temp_c  21.5   :n: | | artist  Example ::  | | blob  4096 B+  ::  | | temp_c  19.0   :n: |      |
| | setpt   22.0   :n: | | title   Track 3 ::  | | seq   88213   :n:  | +--------------------+      |
| | fan     2      :n: | | duration 245.0 :n: | | 0 subs · 940 w/s   |                             |
| | mode    auto   ::  | | time    12.75  :n: | |        [n]         |                             |
| | ac      true   :b: | | 2 subs             | +--------------------+                             |
| | 3 subs · 1 wait    | +--------------------+                                                    |
| +--------------------+                                                                           |
+--------------------------------------------------------------------------------------------------+
```

- **Data shown**: every object known to the inspector model (INSPECTOR-UI §5), with path, attributes, encodings, qualifiers, last change time, subscriber and waiting counts, writes per second and sparklines.
- **Interactions**: hover lift; click or Enter opens the drawer; Pin; chips filter by directory, recency or nopersist; `/` focuses search; `p` pauses live updates (tiles freeze, a "Paused · 1 203 events buffered" pill appears, and resuming applies the buffered state without flashes); `j`/`k` move focus; the context menu is described in 4.12.
- **Empty**: section 4.9 "Empty" or "Not connected".
- **Loading**: 8 skeleton tiles in the grid.
- **Error**: connection pill states (4.10); objects with decode errors show the tile error caption.

### 5.2 Object detail: drawer over Board, `#/board/obj/<url-encoded path>`

```
+------------------------------------------------------------+-------------------------------------+
| (board dimmed by scrim)                                    | /pps/demo/hvac/                  (x)|
|                                                            | status                    (copy)(⧉) |
|                                                            | [ Copy as PPS text ]                |
|                                                            |                                     |
|                                                            | PPS TEXT                            |
|                                                            | +---------------------------------+ |
|                                                            | | @status                         | |
|                                                            | | temp_c:n:21.5                   | |
|                                                            | | setpoint_c:n:22.0               | |
|                                                            | | fan:n:2                         | |
|                                                            | | mode::auto                      | |
|                                                            | | ac:b:true                       | |
|                                                            | +---------------------------------+ |
|                                                            | ATTRIBUTES                          |
|                                                            | name       value  enc  q  changed   |
|                                                            | temp_c     21.5   :n:     0.4 s     |
|                                                            | ...                                 |
|                                                            | OPEN DESCRIPTORS                    |
|                                                            | pid 4100 prio 10 delta+wait (wait)  |
|                                                            | pid 4102 prio 21 full      (idle)   |
|                                                            | EVENTS                              |
|                                                            | 12:00:01.204 w temp_c=21.5          |
+------------------------------------------------------------+-------------------------------------+
```

- **Data shown**: the full object as PPS text, the attribute table with history, open descriptors (OCB rows), and the per-object event log.
- **Interactions**: copy buttons (a toast confirms "Copied"); row expand for history; `[`/`]` to move between objects; a deep link reopens the same drawer on reload.
- **Empty**: "No attributes" with the hint `echo "attr::value" >> /pps/<path>`.
- **Loading**: skeleton pre-block and table rows.
- **Error**: if the object is deleted while the drawer is open, the header shows a `--critical` "Deleted 2 s ago" pill and the content freezes at its last state.

### 5.3 Stream (delta stream and timeline): `#/stream`

```
+--------------------------------------------------------------------------------------------------+
| Stream   48 210 events · 214/s                                    ( Follow live: on )  ( Pause ) |
| (All kinds) (writes) (deletes) (create/delete) (truncate) (wait/wake) (journal) (bridge) (limits)|
| [=====|====||=====|==||||||====|===========|=========================================|>]         |
|  -30 s                                  -15 s                                      now           |
|                                                                                                  |
| 12:00:01.204  w   /pps/demo/hvac/status        temp_c:n:21.5                   ocb 7  prio 10    |
| 12:00:01.204  wk  /pps/demo/hvac/status        woke 1 (ocb 9, delta)                             |
| 12:00:01.190  w   /pps/demo/flood/bulk         blob::(4096 B)  seq:n:88213     ocb 3  prio 8     |
| 12:00:01.002  j   journal                      fsync 3 rec 12 288 B                              |
| 12:00:00.977  --  312 events lost (seq 10442-10753)                                              |
+--------------------------------------------------------------------------------------------------+
```

- **Data shown**: the raw event list from the inspector ring buffer (50 000 events), newest first, with kind code, path, compact payload, OCB id and client priority; above it, the timeline track with tick density for the last 30 s (or the selected window).
- **Interactions**: kind chips; search applies; click a path to open the drawer; click a tick to scroll to that event; "Follow live" auto-scroll turns off when the user scrolls; Pause freezes the list; brushing on the track (drag) selects a time window.
- **Empty**: "No events yet".
- **Loading**: 12 skeleton rows.
- **Error**: gap rows for lost datagrams; malformed events in `--critical`.

### 5.4 Subscribers and ?wait: `#/subscribers`

```
+--------------------------------------------------------------------------------------------------+
| Subscribers   14 open · 5 waiting · 0 purged                                                     |
| (All) (waiting) (delta) (full) (.all) (.notify) (purged)                                         |
|                                                                                                  |
| OCB  PID   PRIO  OBJECT                     MODE         FILTER        BACKLOG    STATE          |
| 9    4100  10    /pps/demo/hvac/status      delta+wait   -             0 B        (o waiting)    |
| 11   4120  21    /pps/demo/gauge/speed      delta+wait   f=kph         0 B        (o waiting)    |
| 12   4130  8     /pps/demo/.all             delta        -             61 KiB     (pending)      |
| 15   4200  10    /pps/.notify (group 3)     notify       -             2 ent      (idle)         |
| 16   4210  10    /pps/demo/hvac/control     full         -             -          (purged)       |
|                                                                                                  |
| WAKE HISTORY (last 60 s)        ||||| |||||||| ||| |||||||||                                     |
+--------------------------------------------------------------------------------------------------+
```

- **Data shown**: one row per open OCB that `steled` reported in `open` events; mode and options; filter; backlog bytes from `bl` fields; the state pill (Idle / Pending / Waiting / Purged); a per-row wake sparkline; and a wake histogram over the last 60 s (counts per second).
- **Interactions**: sort by any column; chips; clicking the object opens the drawer; a row pulses (4.7 wake pulse) when its OCB is woken.
- **Empty**: "No open descriptors reported".
- **Loading**: skeleton rows.
- **Error**: an OCB that disappears without a `close` event (missed datagram) is marked "unknown (no close seen)" after a resync sweep stops reporting it.

### 5.5 Persistence and journal health: `#/persistence`

```
+--------------------------------------------------------------------------------------------------+
| Persistence   sync: group (50 ms) · dir /var/stele                                               |
|                                                                                                  |
|   1.84 MiB          4 412            12 ms ago         3              0                          |
|   journal size      records (gen 7)  last fsync        compactions    torn bytes at last start   |
|                                                                                                  |
| +------------------------------------------+  +------------------------------------------------+ |
| | Snapshot                                 |  | Recovery history                               | |
| | gen 7 · 212 KiB · 37 objects             |  | boot 4   replayed 1 203   torn 0 B   ok        | |
| | written 12:00:00 · crc ok                |  | boot 3   replayed 88      torn 37 B  truncated | |
| +------------------------------------------+  +------------------------------------------------+ |
| FSYNC CADENCE (last 60 s)  ||||||||||||||||||||||||||||||||||||||                               |
+--------------------------------------------------------------------------------------------------+
```

- **Data shown**: values from `j` (journal), `cp` (compaction) and `rc` (recovery) events: sync mode, journal size and record count, generation, last fsync age, compaction count, snapshot size and generation, and the recovery history (records replayed, torn bytes truncated, result).
- **Numbers are Stele's own counters only**, and the screen shows no comparisons.
- **Interactions**: hovering a numeral shows its source event; click "recovery history" rows to open the Stream filtered to `rc`.
- **Empty**: "No journal events yet (is persistence disabled with -S none?)".
- **Loading**: skeleton numerals.
- **Error**: a `journal_error` event shows a `--critical` banner with the errno text and "writes are being rejected" (see [PERSISTENCE.md](PERSISTENCE.md)).

### 5.6 Bridges: `#/bridges`

```
+--------------------------------------------------------------------------------------------------+
| Bridges                                                                                          |
| +---------------------------------------------+  +---------------------------------------------+ |
| | MQTT 3.1.1                 (o connected)    |  | QPP mirror                  (stretch · off) | |
| | broker 10.0.2.2:1883 · client stele-qemu1   |  | root /dev/qpp/stele                         | |
| | published 18 220   acked 18 219   inflight 1|  | topics 0   writes 0   type conflicts 0      | |
| | inbound 12   rejected 0   reconnects 2      |  |                                             | |
| | last error: -                               |  | [ How to enable ]                           | |
| +---------------------------------------------+  +---------------------------------------------+ |
| TOPIC MAP                                                                                        |
| /pps/demo/hvac/status temp_c  ->  stele/qemu1/state/demo/hvac/status/temp_c   (retained, qos 1)  |
+--------------------------------------------------------------------------------------------------+
```

- **Data shown**: `br` events from `stele-bridge` (state, counters, last error, backoff seconds) and the topic map derived from the bridge's `map` events (see [BRIDGES.md](BRIDGES.md)).
- **Interactions**: copy topic; click a PPS path to open the drawer.
- **Empty**: "stele-bridge is not running or not reporting."
- **Loading**: skeleton cards.
- **Error**: the state pill turns `--warning` "backoff 8 s" or `--critical` "auth failed", with the last error line in mono.

### 5.7 Replay: `#/replay`

```
+--------------------------------------------------------------------------------------------------+
| Replay   hvac-demo.stelerec · 3 m 12 s · 9 840 events                 ( Load file ) ( Export )   |
|                                                                                                  |
| [|||| ||||||| |||||| ||||  |||||||||  |||||||| ||||||| ||||||  ||||||  ||||| |||||]              |
|                       ^ 01:12.430                                                                |
|  ( |<< )  ( < )  ( > play )  ( > )  ( >>| )    speed (0.25x) (1x) (4x) (16x)                     |
|                                                                                                  |
| +------------------------------+ +------------------------------+ +------------------------------+|
| | (board tiles at playhead)    | |                              | |                              ||
| +------------------------------+ +------------------------------+ +------------------------------+|
| To re-inject on the target:  stele-replay -s 1 hvac-demo.stelerec          (copy)                |
+--------------------------------------------------------------------------------------------------+
```

- **Data shown**: a loaded `.stelerec` recording, or the live buffer frozen ("Replay the last 5 minutes"); the board state reconstructed at the playhead; the events around the playhead.
- **Interactions**: play/pause (`space`), step (`,` `.`), speed chips, drag the scrubber, export the selection as `.stelerec`. The inspector never writes to the target; the copyable `stele-replay` command is how a user re-injects a recording on QNX (see [INSPECTOR-UI.md](INSPECTOR-UI.md) §7).
- **Empty**: a drop zone panel: "Drop a .stelerec file or press Load file", with a dashed border.
- **Loading**: loading dots plus "Parsing 9 840 events".
- **Error**: an invalid file panel with the line number and reason.

### 5.8 Settings and connection: `#/settings`

```
+--------------------------------------------------------------------------------------------------+
| Settings                                                                                         |
|                                                                                                  |
| CONNECTION                                                                                       |
| Listen on        [ udp://0.0.0.0:5599          ]   (o receiving · last event 0.1 s ago)          |
| Serial device    [ (none)                     v]                                                 |
| Target label     [ qemu-x86_64                 ]                                                 |
| Lost datagrams   312 since start                                                                 |
|                                                                                                  |
| DISPLAY                                                                                          |
| Theme            ( System ) ( Dark ) ( Light )                                                   |
| Reduce motion    ( Follow system ) ( Always ) ( Never )                                          |
| Stale after      [ 10 min v]                                                                     |
| Redact values    [ off ]   (values hidden in UI and exports)                                     |
|                                                                                                  |
| BUFFER                                                                                           |
| Keep events      [ 50 000 v]                                                                     |
|                                                         ( Reset view )  ( Save )                 |
+--------------------------------------------------------------------------------------------------+
```

- **Data shown**: server listen address, receive status, lost-datagram count, and display preferences stored in `localStorage`.
- **Interactions**: segmented choices; Save applies and shows a toast; changing the listen address restarts the server listener and shows a spinner on the Save button until the server confirms.
- **Error**: "Port 5599 is in use" inline error under the field.

## 6. Motion specification

| What | Property | Duration | Easing | Stagger | Reduced motion |
|---|---|---|---|---|---|
| Button colour | `background-color`, `color`, `border-color` | 180 ms | `--ease-out` | - | unchanged (colour only) |
| Button press | `scale` | 100 ms | `--ease-standard` | - | off |
| Icon button press | `scale .95` | 150 ms | `--ease-standard` | - | off |
| Tile hover lift | `translate`, `box-shadow` | 150 ms | `--ease-out` | - | shadow and border only, no translate |
| Tile hover pill | `opacity` | 75 ms | `--ease-out` | - | unchanged |
| Tab indicator | `transform` | 300 ms | `--ease-out-quint` | - | instant |
| Search expand | `width` | 300 ms | `--ease-out-quint` | - | instant |
| Drawer in / out | `translate` | 350 / 250 ms | `--ease-drawer` | - | crossfade 150 ms |
| Scrim | `opacity` | 200 ms | `--ease-standard` | - | unchanged |
| Toast in / out | `scale`, `opacity` | 200 / 150 ms | `--ease-out-expo` | 60 ms between stacked toasts | opacity only |
| Tile enter | `opacity`, `filter: blur(2px → 0)` | 200 ms | `--ease-standard` | - | opacity only |
| Initial board cascade | `translate 0 40px → 0`, `opacity` | 700 ms | `--ease-out-expo` | 60 ms, cap 300 ms | none |
| Value flash | `background-color` | 450 ms | `--ease-out` | - | replaced by delta bar |
| Delta bar fade | `opacity` | 300 ms after 1.5 s hold | `--ease-out` | - | hard off after 1.5 s |
| Wake pulse | `scale 1 → 2`, `opacity 1 → 0` | 1000 ms | `cubic-bezier(0,0,.2,1)` | - | solid dot 300 ms |
| Grid reflow (FLIP) | `transform` | 300 ms | `--ease-out-quint` | - | instant |
| Chip enter | `translateY(10px) scale(.9) → none`, `opacity` | 200 ms | `--ease-out-expo` | 30 ms | instant |
| Skeleton shimmer | `background-position` | 1500 ms, infinite | linear | - | static |
| Screen change | outgoing content `opacity 1 → 0` 120 ms, then incoming `opacity 0 → 1` with `translateY(8px → 0)` | 120 + 200 ms | `--ease-out-expo` | - | instant swap |

Rules:

- Animate only `transform`, `translate`, `scale`, `opacity`, `filter` and colours. Never animate `width` or `height` on tiles, except the 22 px attribute row collapse, which is one row only.
- No scroll-linked parallax and no scroll hijacking. Native scroll is used everywhere. The header fade is static CSS, not scroll-driven.
- Hover effects exist only inside `@media (hover:hover)`, as both references do.
- At most one flash per attribute per 250 ms (burst limiter, 4.7).
- No looping animation runs at rest except spinners and skeletons while loading.
- Reduced motion is detected with `@media (prefers-reduced-motion: reduce)` and with the Settings override.

## 7. Accessibility

Target: WCAG 2.2 AA.

### 7.1 Contrast (computed from the token values above; WCAG relative luminance, alpha colours composited over the stated background)

| Theme | Foreground | Background | Ratio | Result | Use allowed |
|---|---|---|---|---|---|
| dark | text-primary `#ffffff` | page `#141414` | 18.42:1 | AAA | all text |
| dark | text-primary `#ffffff` | card `#212020` | 16.25:1 | AAA | all text |
| dark | text-primary `#ffffff` | elevation `#323131` | 12.97:1 | AAA | all text |
| dark | text-secondary `#aeabab` | page `#141414` | 8.08:1 | AAA | body text |
| dark | text-secondary `#aeabab` | card `#212020` | 7.13:1 | AAA | body text |
| dark | text-secondary `#aeabab` | elevation `#323131` | 5.69:1 | AA | body text |
| dark | text-tertiary `#918f8f` | page `#141414` | 5.73:1 | AA | body text |
| dark | text-tertiary `#918f8f` | card `#212020` | 5.05:1 | AA | body text |
| dark | text-tertiary `#918f8f` | elevation `#323131` | 4.03:1 | AA large / UI only | not for small text on badges |
| dark | text-quaternary `#434242` | page `#141414` | 1.84:1 | fail | decorative only |
| dark | text-disabled `#3a3838` | card `#212020` | 1.40:1 | fail | disabled controls (exempt), always paired with `aria-disabled` |
| dark | change `#3384fc` | page `#141414` | 5.13:1 | AA | links, change text |
| dark | change `#3384fc` | card `#212020` | 4.53:1 | AA | links, change bar (non-text needs 3:1) |
| dark | success `#00af5d` | card `#212020` | 5.64:1 | AA | status text |
| dark | warning `#cf9200` | card `#212020` | 6.01:1 | AA | status text |
| dark | critical `#ef7759` | card `#212020` | 5.77:1 | AA | status text |
| dark | `#0d0d0d` on primary button `#ffffff` | | 19.44:1 | AAA | button label |
| dark | `#0d0d0d` on primary hover `#e8e6e4` | | 15.61:1 | AAA | button label |
| dark | `#ffffff` on accent `#1437ff` | | 6.95:1 | AA | accent button label |
| dark | `#ffffff` on accent hover `#1434e8` | | 7.82:1 | AAA | accent button label |
| dark | `#ffffff` on secondary button `#323131` | | 12.97:1 | AAA | button label |
| dark | accent fill `#1437ff` | card `#212020` | 2.34:1 | fail (non-text) | never as the only indicator; this is why `--change` uses `#3384fc` |
| dark | focus ring `#ffffff` | page `#141414` | 18.42:1 | pass (non-text 3:1) | focus |
| dark | border-primary `#f7f5f31f` | page `#141414` | 1.38:1 | fail (non-text) | decorative separation only; no control relies on it alone |
| dark | border-hover `#f8f5f233` | card `#212020` | 1.87:1 | fail (non-text) | decorative |
| light | text-primary `#0d0d0d` | paper `#f7f5f3` | 17.87:1 | AAA | all text |
| light | text-primary `#0d0d0d` | card `#ffffff` | 19.44:1 | AAA | all text |
| light | text-primary `#0d0d0d` | elevation `#f2f1f0` | 17.23:1 | AAA | all text |
| light | text-secondary `#6e6a69` | paper `#f7f5f3` | 4.92:1 | AA | body text |
| light | text-secondary `#6e6a69` | card `#ffffff` | 5.35:1 | AA | body text |
| light | text-secondary `#6e6a69` | elevation `#f2f1f0` | 4.74:1 | AA | body text |
| light | text-tertiary `#9a9796` | paper `#f7f5f3` | 2.67:1 | fail | decorative only; placeholders use text-secondary in light |
| light | text-tertiary `#9a9796` | card `#ffffff` | 2.90:1 | fail | decorative only |
| light | change / accent `#0700ff` | card `#ffffff` | 8.56:1 | AAA | links, change |
| light | success `#007a3b` | card `#ffffff` | 5.46:1 | AA | status text |
| light | success `#00af5d` (not used) | card `#ffffff` | 2.88:1 | fail | rejected |
| light | warning `#956400` | card `#ffffff` | 5.12:1 | AA | status text |
| light | critical `#bd3c1f` | card `#ffffff` | 5.48:1 | AA | status text |
| light | `#ffffff` on primary button `#0d0d0d` | | 19.44:1 | AAA | button label |
| light | `#ffffff` on accent `#0700ff` | | 8.56:1 | AAA | button label |
| light | focus ring `#0d0d0d` | paper `#f7f5f3` | 17.87:1 | pass (non-text) | focus |
| light | border-primary `#0d0d0d1f` | paper `#f7f5f3` | 1.29:1 | fail (non-text) | decorative only |

Consequences: the tile edge is decorative, because the card is also identified by its content and layout. Every interactive control has either a fill that meets 3:1, a text label, or a focus ring that meets 3:1. Inputs get a stronger border, `--text-tertiary` in dark mode (4.03:1 on elevation; 5.05:1 on card) and `--text-secondary` in light mode, so that their edge meets 3:1. This is a **chosen** deviation from the references' hairline input borders.

### 7.2 Focus

- A 2 px solid `--border-active` outline with a 2 px offset on every focusable element, shown with `:focus-visible` only. The pattern is Savee's (`focus-visible:outline-2 outline-offset-2`); the colour is **chosen** for contrast, because Cosmos's `--color-border-primary` ring is 12 % alpha and fails 3:1.
- Tiles show the lift and the ring.
- The drawer traps focus, returns focus to the opening tile on close, and labels itself with `aria-labelledby` pointing to the object name.

### 7.3 Keyboard map

| Key | Action | Scope |
|---|---|---|
| `Tab` / `Shift+Tab` | move focus | global |
| `1` … `6` | Board, Stream, Subscribers, Persistence, Bridges, Replay | global, when no input is focused |
| `,` (comma) then `s` | Settings | global |
| `/` | focus search | global |
| `Esc` | close drawer, menu or tooltip; clear search if it is focused | global |
| `j` / `k` or arrows | next / previous tile or row | Board, Stream, Subscribers |
| `Enter` | open detail | tile, row |
| `[` / `]` | previous / next object | drawer |
| `p` | pause / resume live | Board, Stream |
| `.` / `,` | step one event forward / back | Replay |
| `space` | play / pause | Replay |
| `Shift+F10` or context-menu key | open context menu | tile, row |
| `t` | cycle theme | global |
| `?` | open the shortcut sheet | global |

Tabs follow the WAI-ARIA tabs pattern: arrow keys move between tabs and activation is automatic. Single-letter shortcuts are disabled while an input has focus and can be turned off in Settings (WCAG 2.1.4).

### 7.4 Reduced motion

Under `prefers-reduced-motion: reduce`, or the Settings "Always": no translate or scale animations, no cascade, no shimmer and no FLIP. Flashes become the static delta bar. Opacity fades of 150 ms or less remain, because they do not cause vestibular motion. Both references gate motion the same way (`motion-reduce:transition-none`, `@media (prefers-reduced-motion:reduce)`).

### 7.5 Screen readers

- Landmarks: `header`, `nav` (tabs), `main`, `aside` (drawer, `role="dialog"`, `aria-modal="true"`).
- Tile: `<article aria-labelledby>` with the object name. The attribute list is a `<dl>`. The encoding badge has `aria-label="encoding n, numeric"`. Sparklines have `role="img"` and `aria-label="temp_c, last 60 values, min 19.0, max 22.4"`.
- Live updates are **not** announced per change, because a 200 events/s stream would flood a screen reader. A polite live region announces a summary every 10 s at most ("12 objects changed in the last 10 seconds"), and only for pinned objects when the user enables "Announce pinned changes" in Settings.
- Status pills spell out their state in text.
- Icons are inline SVG with `aria-hidden="true"`. Icon buttons carry `aria-label`.
- Tables use `<table>` with `<th scope>` and `aria-sort`.

## 8. Responsive rules

| Width | Header | Board | Drawer | Tables |
|---|---|---|---|---|
| < 600 | 56 px header: wordmark, search icon button (search opens full width), menu icon button; tabs move to a bottom bar, 56 px tall, icons with labels | 1 column, 12 px gap, tile radius 12 px, padding 12 px | full screen sheet, slides up (`translate 0 100%` → 0) with `--ease-drawer` | become stacked cards: label/value pairs |
| 600-979 | tabs collapse into a "Board ▾" menu pill; search 280 px | 2 columns | 420 px | horizontal scroll with a sticky first column |
| 980-1279 | full tabs; search 320 → 420 px on focus | 3 columns | 480 px | full |
| 1280-1599 | full | 4 columns | 480 px | full |
| 1600-2199 | full | 5 columns | 520 px | full |
| ≥ 2200 | full | 6 columns, max tile width 420 px, centred | 560 px | full |

Touch: minimum target 44 × 44 px. Long-press opens the context menu. Hover-only affordances (the Pin pill) are always visible on `(hover:none)` devices, at 70 % opacity.

## 9. Implementation notes

- **Stack**: plain HTML, CSS and vanilla JavaScript (ES2020 modules), served by the Python standard-library server in `tools/stele-inspect/`. No framework, no bundler and no npm dependency at runtime. Reasons: offline use on a lab laptop, nothing to install beyond Python 3, and a small attack surface.
- **Files (planned)**: `tools/stele-inspect/static/index.html`, `static/css/tokens.css` (the block below), `static/css/components.css`, `static/js/app.js`, `static/js/model.js`, `static/js/board.js`, `static/fonts/`.
- **Fonts**: self-hosted woff2 only, never a CDN.
  - Inter 4.x from the upstream release at <https://github.com/rsms/inter/releases> (OFL 1.1): `InterVariable.woff2` and `InterVariable-Italic.woff2`.
  - Albert Sans from <https://github.com/google/fonts/tree/main/ofl/albertsans> (OFL 1.1), variable TTF converted to woff2 with fontTools (`pyftsubset --flavor=woff2 --unicodes=U+0000-00FF,U+2000-206F,U+2190-21FF`).
  - DM Mono 300/400/500 from <https://github.com/google/fonts/tree/main/ofl/dmmono> (OFL 1.1), converted the same way.
  - Each family's `OFL.txt` sits next to its files.
  - `font-display: swap`, with metric-matched fallbacks using `size-adjust`, as both references do. Savee's `saveeFont Fallback` uses Arial with `size-adjust: 107.89%`, `ascent-override: 89.79%`, `descent-override: 22.36%`. Stele reuses these numbers for its Inter fallback because the underlying font is the same Inter 4.x. The Albert Sans and DM Mono fallback overrides will be computed with fontTools during implementation and are not yet known.
- **Icons**: inline SVG, 16 px and 20 px, 1.5 px stroke, drawn for Stele or taken from Lucide (<https://lucide.dev>, ISC licence) with the licence noted. No icon fonts and no emoji.
- **Colour space**: hex values in tokens. Cosmos ships `lab()` equivalents for wide-gamut displays; Stele does not need them.
- **No paid assets**: no paid fonts, no stock images and no hosted services. The inspector shows no images at all.

CSS custom properties block (ready to paste into `tokens.css`):

```css
/* stele-inspect tokens. Values from savee.com and cosmos.so CSS unless noted in docs/DESIGN.md. */
@font-face { font-family: "Inter"; src: url("../fonts/InterVariable.woff2") format("woff2"); font-weight: 100 900; font-style: normal; font-display: swap; }
@font-face { font-family: "Inter Fallback"; src: local("Arial"); ascent-override: 89.79%; descent-override: 22.36%; line-gap-override: 0%; size-adjust: 107.89%; }
@font-face { font-family: "Albert Sans"; src: url("../fonts/AlbertSans-Variable.woff2") format("woff2"); font-weight: 100 900; font-style: normal; font-display: swap; }
@font-face { font-family: "DM Mono"; src: url("../fonts/DMMono-Regular.woff2") format("woff2"); font-weight: 400; font-style: normal; font-display: swap; }
@font-face { font-family: "DM Mono"; src: url("../fonts/DMMono-Medium.woff2") format("woff2"); font-weight: 500; font-style: normal; font-display: swap; }

:root {
  color-scheme: dark;
  /* type */
  --font-ui: "Inter", "Inter Fallback", system-ui, sans-serif;
  --font-display: "Albert Sans", "Inter", "Inter Fallback", sans-serif;
  --font-mono: "DM Mono", ui-monospace, "SFMono-Regular", Menlo, Consolas, monospace;
  --font-features: "liga" 1, "calt" 1, "cv01" 1, "ss07" 1;
  --type-caption: 400 12px/1.17 var(--font-ui);      --track-caption: -0.02em;
  --type-xs: 400 13px/calc(19 / 13) var(--font-ui);  --track-xs: 0.13px;
  --type-sm: 400 14px/calc(20 / 14) var(--font-ui);  --track-sm: -0.28px;
  --type-base: 500 16px/calc(22 / 16) var(--font-ui);--track-base: -0.16px;
  --type-xl: 500 18px/calc(24 / 18) var(--font-ui);  --track-xl: -0.27px;
  --type-2xl: 500 21px/calc(27 / 21) var(--font-ui); --track-2xl: -0.63px;
  --type-heading: 400 20px/1.15 var(--font-display); --track-heading: -0.02em;
  --type-heading-lg: 300 26px/1.15 var(--font-display); --track-heading-lg: -0.02em;
  --type-display: 300 32px/1.1 var(--font-display);  --track-display: -0.03em;
  --type-display-lg: 300 48px/1 var(--font-display); --track-display-lg: -0.03em;
  --type-mono: 400 13px/1.5 var(--font-mono);
  --type-mono-sm: 400 11px/1.45 var(--font-mono);

  /* spacing (4 px base) */
  --space-1: 4px; --space-2: 8px; --space-3: 12px; --space-4: 16px; --space-5: 20px;
  --space-6: 24px; --space-8: 32px; --space-10: 40px; --space-12: 48px; --space-16: 64px;
  --header-height: 56px; --header-outer-height: 92px; --header-pad-x: 32px;
  --page-margin: 28px;

  /* radius */
  --radius-element: 3px; --radius-sm: 6px; --radius-xl: 12px; --radius-2xl: 16px;
  --radius-3xl: 24px; --radius-4xl: 32px; --radius-pill: 9999px;

  /* shadow */
  --shadow-small: 0 1px 8px 0 #0000000d;
  --shadow-medium: 0 2px 12px 0 #00000005, 0 4px 16px 0 #0000001a;
  --shadow-large: 0 6px 44px 0 #00000026, 0 4px 8px 0 #00000008;
  --shadow-lift: 0 20px 25px -5px #0000001a, 0 8px 10px -6px #0000001a;
  --shadow-lift-dark: 0 24px 80px #0000008c;
  --shadow-icon: 0 3px 12px 0 rgba(0, 0, 0, .05);

  /* motion */
  --ease-out: cubic-bezier(.25, .25, 0, 1);
  --ease-out-expo: cubic-bezier(.16, 1, .3, 1);
  --ease-out-quint: cubic-bezier(.22, 1, .36, 1);
  --ease-in-out: cubic-bezier(.3, 0, 0, 1);
  --ease-standard: cubic-bezier(.4, 0, .2, 1);
  --ease-drawer: cubic-bezier(.32, .72, 0, 1);
  --ease-pop: cubic-bezier(.34, 1.56, .64, 1);
  --dur-instant: 75ms; --dur-fast: 150ms; --dur-over: 180ms; --dur-enter: 200ms;
  --dur-over-long: 300ms; --dur-slide: 350ms; --dur-zoom: 400ms; --dur-flash: 450ms;
  --dur-reveal: 700ms; --stagger: 60ms; --stagger-cap: 300ms;

  /* z-index */
  --z-base: 0; --z-elevated: 100; --z-sticky: 200; --z-overlay: 300; --z-popover: 400;
  --z-modal: 500; --z-tooltip: 600; --z-toast: 650; --z-drag: 700; --z-max: 9999;

  /* colour: dark (default) */
  --bg-page: #141414;
  --bg-card: #212020;
  --bg-elevation: #323131;
  --bg-light-elevation: #212020;
  --bg-toast: #242424;
  --bg-hover-subtle: #181818;
  --bg-hover-secondary: #3e3d3d;
  --bg-scrim: rgb(13 13 13 / .4);
  --text-primary: #ffffff;
  --text-secondary: #aeabab;
  --text-tertiary: #918f8f;
  --text-quaternary: #434242;
  --text-disabled: #3a3838;
  --text-inverted: #0d0d0d;
  --border-primary: #f7f5f31f;
  --border-hover: #f8f5f233;
  --border-active: #ffffff;
  --border-input: #918f8f;
  --button-primary: #ffffff;
  --button-primary-hover: #e8e6e4;
  --button-secondary: #323131;
  --accent: #1437ff;
  --accent-hover: #1434e8;
  --change: #3384fc;
  --success: #00af5d;
  --warning: #cf9200;
  --critical: #ef7759;
  --selection-bg: #ffffff;
  --selection-fg: #0d0d0d;
}

:root[data-theme="light"] {
  color-scheme: light;
  --bg-page: #f7f5f3;
  --bg-card: #ffffff;
  --bg-elevation: #f2f1f0;
  --bg-light-elevation: #fcfbfa;
  --bg-toast: #ffffff;
  --bg-hover-subtle: #f9f8f8;
  --bg-hover-secondary: #e8e6e4;
  --bg-scrim: rgb(13 13 13 / .4);
  --text-primary: #0d0d0d;
  --text-secondary: #6e6a69;
  --text-tertiary: #9a9796;
  --text-quaternary: #d0cdcd;
  --text-disabled: #d0cdcd;
  --text-inverted: #ffffff;
  --border-primary: #0d0d0d1f;
  --border-hover: #5c57542e;
  --border-active: #0d0d0d;
  --border-input: #6e6a69;
  --button-primary: #0d0d0d;
  --button-primary-hover: #232323;
  --button-secondary: #f2f1f0;
  --accent: #0700ff;
  --accent-hover: #1f18fe;
  --change: #0700ff;
  --success: #007a3b;
  --warning: #956400;
  --critical: #bd3c1f;
  --selection-bg: #0d0d0d;
  --selection-fg: #ffffff;
}

@media (min-width: 1600px) { :root { --page-margin: 32px; } }
@media (max-width: 1024px) { :root { --page-margin: 20px; } }
@media (max-width: 599px)  { :root { --page-margin: 16px; --header-pad-x: 16px; } }

html, body {
  background: var(--bg-page);
  color: var(--text-primary);
  font: var(--type-sm);
  letter-spacing: var(--track-sm);
  font-feature-settings: var(--font-features);
  font-optical-sizing: auto;
  -webkit-font-smoothing: antialiased;
  -moz-osx-font-smoothing: grayscale;
  font-synthesis: none;
}
::selection { background: var(--selection-bg); color: var(--selection-fg); }
.num { font-variant-numeric: tabular-nums; }
@media (prefers-reduced-motion: reduce) {
  *, *::before, *::after { animation-duration: 1ms !important; animation-iteration-count: 1 !important; transition-duration: 1ms !important; }
}
```

The `System` theme option sets `data-theme` from `matchMedia("(prefers-color-scheme: light)")`. The dark default is **chosen**: the demo video is recorded in dark mode, and both references ship complete dark token sets.

## 10. Do not

- No purple-to-blue or any other colourful gradient. The only gradient allowed is the page-colour fade under the header.
- No glassmorphism: no frosted panels over colourful blobs and no glowing orbs. A `backdrop-filter` blur is allowed only on the floating header band and on icon buttons, as on Cosmos (`backdrop-blur-2xl`), and only over the plain page colour.
- No emoji, anywhere, including icons, toasts and empty states.
- No Roboto, Space Grotesk or system-UI-only look. Inter is used because Savee uses it, and only with Savee's feature settings.
- No stock SaaS hero, marketing copy, illustration, mascot or "dashboard template" look (no KPI cards with coloured up/down arrows).
- No copied brand assets: no Savee or Cosmos logos, wordmarks, names, icons, imagery or copy, and no use of Cosmos Oracle or Basis Grotesque files, even locally.
- No fabricated metrics. Every number on screen comes from a Stele event. Empty states say "no data"; they never show placeholder numbers.
- No performance comparisons with QNX-provided software or other systems on any screen (QNX licence §4.6(i)).
- No colour as the only signal. Every state has text or a shape too.
- No rectangular buttons, heavy drop shadows at rest, or borders thicker than 1 px, except focus rings and the 2 px change bar.

## 11. Replica fidelity

| Reference trait | Stele reproduction | Fidelity | Why |
|---|---|---|---|
| Savee UI font Inter Variable with `cv01`, `ss07`, `liga`, `calt` | same font, same settings | exact | Inter is OFL; the served file is Inter 4.001 |
| Savee type scale with negative tracking | same sizes, line heights and tracking | exact | values copied from `--text-*` |
| Savee tile: 16 px radius, muted fill, lift 8 px, shadow-xl on hover, 150 ms ease-out | same values | exact (light), close (dark) | in dark mode Stele uses the deeper Savee shadow because 10 % black is invisible on `#141414` |
| Savee hover pill in the tile corner, 75 ms | "Pin" pill, same geometry and timing | exact | wording changed |
| Savee reveal stagger 60 ms, 700 ms expo-out | same | exact | cap value derived |
| Savee pill buttons (`px-10 py-5`, `/80` hover, opacity .6 disabled, 2 px outline offset 2 px) | same geometry and states | close | hover uses the Cosmos explicit hover colour instead of an 80 % mix so that hover is identical in both themes |
| Savee masonry feed (logged-in app) | masonry board | approximate | the feed is behind login and was not inspected; the home page shows fixed-height rows |
| Cosmos semantic colour system, light and dark | all roles mapped 1:1 | exact | hex values from CSS |
| Cosmos warm paper `#f7f5f3` and warm greys | same | exact | |
| Cosmos sticky header 56 / 92 px with page-colour fade | same | close | the fade stops are copied; the scroll-hide behaviour (if any) is JS-driven and was not observed |
| Cosmos segmented tabs with inverted active pill | same | close | the indicator slide timing is chosen (300 ms quint), not extracted |
| Cosmos 32 px round icon buttons with shadow and `active:scale-95` | same | exact | |
| Cosmos pill search, h 48 px | same | exact | |
| Cosmos card (16 px radius, hairline border, `shadow-small`) | same | exact | |
| Cosmos display font Cosmos Oracle (light 300 headings) | Albert Sans 300 | approximate | proprietary font; metric-matched free substitute; open item: visual side-by-side check |
| Cosmos mono Basis Grotesque Pro Mono | DM Mono | close | same foundry, near-identical metrics |
| Cosmos `enter`, `scale-in`, shimmer, dot-wave keyframes | same keyframes | exact | |
| Cosmos z-index layers | same values plus a toast layer | exact | |
| Cosmos focus ring (`ring-2`, 12 % border colour) | 2 px solid white / near-black outline | not reproduced | fails 3:1 non-text contrast |
| Light tertiary text `#9a9796` for placeholders | secondary text in light mode | not reproduced | fails 4.5:1 |
| Both: imagery provides colour | text values, monochrome, colour only for state | approximate | Stele has no images |
| Both: JS-driven page transitions and micro-interactions | CSS-only transitions in section 6 | approximate | JS animation code in hashed chunks was not inspected |

## 12. Sources and evidence

Both home pages were fetched on 2026-12-06 with `curl -L` and a desktop Chrome 124 user-agent. Both returned HTTP 200 (`https://savee.com/` 211 268 bytes; `https://www.cosmos.so/` 404 963 bytes). Every linked stylesheet was downloaded. Font files were fetched only so that their name tables could be read with fontTools; they are not stored in this repository and are not redistributed. Trimmed raw evidence (CSS snippets with their source URLs, font name-table dumps, metric tables, contrast tables) is kept by the maintainer outside the repository, so that no third-party CSS is redistributed here.

Stylesheets inspected:

- Savee: <https://st.savee-cdn.com/_next/static/css/0fb97bfae83ceea6.css> (297 642 bytes, Tailwind v4 build)
- Cosmos: <https://www.cosmos.so/_next/static/chunks/2t-cx-nm47q5k.css> (325 435 bytes, Tailwind v4 build with Lightning CSS light/dark variables), `1xjunzocon7oh.css` (font faces), `1rat1si5qt-gw.css`, `3jdgqrfgzso1n.css`

| Token | Value | Site | File / URL | How obtained |
|---|---|---|---|---|
| UI font | Inter Variable 4.001 (declared `saveeFont`, weights 100-900) | Savee | `@font-face` in `0fb97bfae83ceea6.css`; file `https://st.savee-cdn.com/_next/static/media/0336a89fb4e7fc1d-s.p.woff2` | extracted (CSS) and confirmed from the font name table (family "Inter Variable", OFL 1.1 licence string) |
| Font features | `"liga" 1,"calt" 1,"cv01" 1,"ss07" 1` | Savee | `body,html{…}` in `0fb97bfae83ceea6.css` | extracted |
| Fallback metrics | Arial, ascent 89.79 %, descent 22.36 %, size-adjust 107.89 % | Savee | `@font-face{font-family:saveeFont Fallback…}` | extracted |
| Display font | Cosmos Oracle 300/350/400/500/700/900 | Cosmos | `1xjunzocon7oh.css`; `cosmos_oracle_regular-s.p.13j19qssvlzxn.woff2` | extracted; name table: "Copyright 2022 Dinamo Typefaces GmbH", "ABC Oracle is a trademark of Dinamo", redistribution forbidden |
| Mono font | Basis Grotesque Pro Mono 400 (and italics) | Cosmos | `1xjunzocon7oh.css`; `basis_grotesque_pro_mono-s.3qtx5pjcn9ie6.woff2` | extracted; name table: Colophon Foundry, licence agreement URL (commercial) |
| Display substitute | Albert Sans | - | <https://github.com/google/fonts/tree/main/ofl/albertsans> | derived: metric comparison table in 3.3 |
| Mono substitute | DM Mono | - | <https://github.com/google/fonts/tree/main/ofl/dmmono> | derived: metric comparison and same foundry |
| Dark colours (all roles in 3.1) | see 3.1 | Cosmos | `:root{--lightningcss-light:initial;…}` and `--dark-*` declarations in `2t-cx-nm47q5k.css` | extracted |
| Light colours (all roles in 3.2) | see 3.2 | Cosmos | `--light-*` declarations, same file | extracted |
| `theme-color` | `#f7f5f3` | Cosmos | `<meta name="theme-color">` in `https://www.cosmos.so/` | observed in markup |
| Savee neutral scale | light: gray 50 `#202020` … 950 `#eeeeee`, page `#fdfdfd`; dark: page-dark `#0e0e0e`, gray-900 `#1e1e1e`, white `#fdfdfd`; brand `rgb(62,70,255)`, brand-2 `rgb(107,94,255)` | Savee | `body,html{--color-base-gray-50:…}` and `.theme-dark`/`.theme-light` blocks | extracted; **not used** in Stele's palette (Cosmos's semantic set is complete for both themes); recorded for reference |
| Savee served theme | `<html class="theme-light">` | Savee | `https://savee.com/` | observed in markup |
| UI type scale | 13/14/16/18/21/24/30 px with the tracking in 3.3 | Savee | `--text-xs` … `--text-4xl`, `.type-small`, `.type-base` | extracted |
| Display type scale | caption 12, body-regular 14, body 16, heading-medium 20, heading-large 26, display 32, display-large 48, display-xxlarge 72 | Cosmos | `--text-*` tokens in `2t-cx-nm47q5k.css` | extracted |
| Spacing base | `--spacing: .25rem` | both | both main CSS files | extracted |
| Nav height / page margin | 100 / 80 / 64 / 56 px; margin = round(nav / 3); 22 px below 600 | Savee | `--nav-height`, `--page-margin` and media queries | extracted |
| Header geometry | `--layout-header-height: 56px`, `--layout-header-outer-height: 92px`, `--nav-padding-horizontal: 32px` | Cosmos | `:root{…}` | extracted |
| Header fade | linear gradient of `--color-background-paper` from 100 % to 0 % in 10 stops | Cosmos | inline `style` on `<header data-testid="topnav">` | observed in markup |
| Radii | 2, 4, 6, 8, 12, 16, 24, 32 px, pill; element 3 px; grid corner 6 px | both | `--radius-*`, `--radius-element`, `--grid-corner-radius` | extracted |
| Superellipse corners | `corner-shape: superellipse(var(--corner-smoothness,1.5))` | Savee | `.rounded-2xl,.rounded-3xl,.rounded-lg,.rounded-xl{…}` | extracted |
| Shadows | small / medium / large | Cosmos | `.shadow-small`, `.shadow-medium`, `.shadow-large` | extracted |
| Tile hover shadow | `0 20px 25px -5px #0000001a, 0 8px 10px -6px #0000001a` | Savee | `.hover\:shadow-xl:hover` | extracted |
| Deep shadow | `0 24px 80px #0000008c` | Savee | `--tw-shadow` declaration | extracted (usage element not identified) |
| Icon button | `size-8 rounded-full border border-primary bg-light-elevation shadow-[0_3px_12px_0_rgba(0,0,0,0.05)] backdrop-blur-2xl active:scale-95` | Cosmos | button markup on `https://www.cosmos.so/` | observed in markup |
| Primary button (Cosmos) | `rounded-full h-10 px-5 font-medium text-body-regular bg-button-primary text-inverted hover:bg-hover-primary disabled:bg-elevation disabled:text-tertiary` | Cosmos | button markup | observed in markup |
| Ghost button (Cosmos) | `h-12 px-6 text-secondary hover:bg-transparent hover:text-primary` | Cosmos | button markup | observed in markup |
| Primary button (Savee) | `rounded-full px-10 py-5 bg-primary text-background hover:bg-primary/80 duration-over ease-out aria-disabled:opacity-60 focus-visible:outline-2 focus-visible:outline-offset-2 focus-visible:outline-ring tracking-[-0.01em]` | Savee | button markup on `https://savee.com/` | observed in markup; `duration-over` = 0.18 s from CSS |
| Tile | `rounded-2xl bg-muted transition-[translate,box-shadow] duration-150 ease-out hover:-translate-y-2 hover:shadow-xl focus-visible:-translate-y-2 max-sm:rounded-xl h-80` | Savee | tile markup | observed in markup |
| Tile pill | `absolute top-3 right-3 rounded-full bg-background px-3.5 py-1.5 text-sm font-medium shadow-md opacity-0 duration-75 group-hover/tile:opacity-100` | Savee | tile markup | observed in markup |
| Card | `rounded-2xl border border-primary bg-card shadow-small`; image `duration-400 ease-out group-hover:scale-110` | Cosmos | card markup | observed in markup |
| Search field | `flex h-12 … rounded-full border border-primary bg-card pr-1.5 pl-3` | Cosmos | search markup | observed in markup |
| Easings | see 3.7 | both | `--ease-*` tokens and literal `cubic-bezier()` values | extracted (frequency counts in the evidence notes) |
| Durations | 75, 150, 180, 200, 300, 350, 400, 450, 700, 1000 ms | both | `--transition-duration-*`, `--animate-*`, `duration-*`, inline styles | extracted |
| Stagger | 0, 60, 120, 180, 240, 300 ms | Savee | inline `style="transition-delay:…"` on the home grid | observed in markup |
| Keyframes | `title-in`, `chip-in`, `field-dot-out`, `ping`, `pulse`, `spin` (Savee); `enter`, `scale-in`, `fade-in`, `shimmer-sweep`, `dot-wave-1..3` (Cosmos) | both | `@keyframes` in both CSS files | extracted |
| Z-index | 0, 100, 200, 300, 400, 500, 600, 700, 9999 | Cosmos | `--z-index-*` | extracted |
| Breakpoints | Savee 600 / 980 / 1025 / 1600 / 2200; Cosmos 640 / 768 / 1024 / 1280 / 1536 | both | `@media` rules | extracted |
| Selection | inverted background | Cosmos | `::selection{background-color:var(--background-color-inverted)}` | extracted |
| Reduced motion | `motion-reduce:transition-none` on tiles; `@media (prefers-reduced-motion:reduce)` rules | both | markup and CSS | observed / extracted |
| Masonry layout | not present on either home page | both | - | **derived** (see 4.4) |
| Change colour `#3384fc` as indicator | - | Cosmos value, Stele role | - | **chosen** (contrast) |
| Focus ring colour | - | - | - | **chosen** (contrast) |
| Light success `#007a3b` | Cosmos green-600 | Cosmos | `--color-green-600` | extracted value, **chosen** role |
| Contrast ratios | table 7.1 | - | computed from token values | derived (computed) |

What could not be extracted:

- Logged-in application screens of both sites (feeds, boards, detail views, any masonry behaviour). They require an account and were not accessed.
- JavaScript-driven motion: spring parameters, scroll-linked effects and page transitions live in hashed JS chunks, which were not reverse-engineered.
- Whether Savee's logged-in app defaults to dark. The home page HTML is served with `theme-light`.
- The exact element that uses Savee's `0 24px 80px #0000008c` shadow.
- Cosmos's per-weight display tracking on real headings, beyond the tokens. Some heading classes override tracking inline (`tracking-[-4%]`).
