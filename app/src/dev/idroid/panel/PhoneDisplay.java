// SPDX-License-Identifier: GPL-3.0-or-later
package dev.idroid.panel;

/**
 * The phone's logical size and the pixels drawn per point, fixed for one boot. A root whose
 * own panel is not the iPhone 14 Plus's keeps its panels' size in points and draws its main
 * one at 2 or 3 pixels a point (kernel/identity.cpp). A root of two panels (iPhone19,4: an
 * outer and an inner one) draws both at their own pixels: UIKit knows none of its screens at
 * 2 a point (_UIScreenTypeForScreen), and SpringBoard lays such a screen out with no status
 * bar of its own and takes its touches turned by a quarter.
 */
final class PhoneDisplay {
    static final String PREFS = "phone-display", WIDTH = "points", SCALE = "scale";
    static final String PIXEL_PERFECT = "pixel-perfect", IMMERSIVE = "immersive";
    static final float TALL_MAX = 5f / 2;
    static final int AUTO = -1, IPHONE_14 = -2;
    // 360 pt at 3x is 1080 pixels wide: on the many 1080 x 2340 (19.5:9) phones, such as the
    // Galaxy A56, the tall-screen height below makes it exactly the panel's resolution, so iOS
    // draws no more pixels than the screen has. kernel/identity.cpp accepts the same widths.
    static final int[] WIDTHS = {320, 346, 360, 390, 406, 460, 520};
    /** The panels of a root with no identity file: iPhone19,4's outer and inner (kernel/iokit.cpp). */
    static final int[] DEFAULT_PANEL = {1398, 2034}, DEFAULT_INNER = {2007, 2853};
    private final int shortSide, longSide, usableHeight;
    private final boolean fillTall;
    final int requestedWidth, points, quality, scale, width, height;
    /** Whether the root's own panels are drawn (no choice of points), and the inner one's size (0: none). */
    final boolean own;
    final int innerWidth, innerHeight;

    PhoneDisplay(int requested, int quality) {
        this(requested, quality, false);
    }

    PhoneDisplay(int requested, int quality, boolean saving) {
        this(requested, quality, saving, 0, 0);
    }

    PhoneDisplay(int requested, int quality, boolean saving, int shortSide, int longSide) {
        this(requested, quality, saving, shortSide, longSide, 0);
    }

    PhoneDisplay(int requested, int quality, boolean saving, int shortSide, int longSide, int navigation) {
        this(requested, quality, saving, shortSide, longSide, navigation, false);
    }

    PhoneDisplay(int requested, int quality, boolean saving, int shortSide, int longSide,
                 int navigation, boolean fillTall) {
        this.shortSide = shortSide;
        this.longSide = longSide;
        this.fillTall = fillTall;
        // Keep Auto's width tied to the physical panel. Only the tall-screen extension
        // uses the room left by MainActivity.aboveNavigationBar, down to the stock aspect.
        // Immersive still subtracts that inset when the panel is taller than 22.5:9, then
        // the ceiling is applied to the usable ratio.
        usableHeight = navigationRoom(shortSide, longSide, navigation, fillTall)
                ? longSide - navigation : longSide;
        this.quality = quality == AUTO || quality == 2 ? quality : 3;
        scale = this.quality == AUTO ? (saving ? 2 : 3) : this.quality;
        if (requested == IPHONE_14) {
            // Some apps estimate keyboard height from a table of known screen sizes.
            // A 390 pt width alone can still be taller than the iPhone 14 (#3834).
            requestedWidth = IPHONE_14;
            points = 390;
        } else if (requested == AUTO) {
            requestedWidth = AUTO;
            points = autoPoints(shortSide, longSide, scale, fillTall);
        } else {
            int valid = 390;
            for (int w : WIDTHS) if (w == requested) valid = w;
            requestedWidth = valid;
            points = valid;
        }
        width = points * scale;
        // Round in points first so both backing scales have the same layout and even pixels.
        // Extend the iPhone layout on tall phones, up to 22.5:9 when Immersive is on.
        // Keep the stock layout on tablets, foldable inner displays and unusually long screens.
        float ratio = shortSide > 0 ? (float) usableHeight / shortSide : 0;
        if (fillTall && ratio > 21f / 9) ratio = Math.min(ratio, TALL_MAX);
        else if (ratio < 844f / 390 || ratio > 21f / 9) ratio = 844f / 390;
        // The iPhone 14 preset stays 390 × 844 pt even when Immersive would extend the layout.
        height = (requested == IPHONE_14 ? 844 : 2 * Math.round(points * ratio / 2)) * scale;
        own = false;
        innerWidth = innerHeight = 0;
    }

    /** The root's own panel (pixels at 3 a point) and its inner one (0 by 0: none). */
    PhoneDisplay(int[] panel, int[] inner, int quality, boolean saving) {
        shortSide = longSide = usableHeight = 0;
        this.quality = quality == AUTO || quality == 2 ? quality : 3;
        scale = this.quality == AUTO ? (saving ? 2 : 3) : this.quality;
        points = panel[0] / 3;
        requestedWidth = points;
        width = panel[0] / 3 * scale;
        height = panel[1] / 3 * scale;
        own = true;
        fillTall = false;  // the panels are drawn whole at their own size
        // The inner panel keeps its own pixels at any quality (kernel/iokit.cpp's panel_at).
        innerWidth = inner[0];
        innerHeight = inner[1];
    }

    static PhoneDisplay of(java.io.File home, int requested, int quality, boolean saving) {
        return of(home, requested, quality, saving, 0, 0, 0, false);
    }

    /**
     * The display for the root under `home`: the iPhone 14 Plus's (1170x2532, the size the
     * points choice is made for) by the points asked for, any other by its own panels.
     */
    static PhoneDisplay of(java.io.File home, int requested, int quality, boolean saving,
            int shortSide, int longSide, int navigation, boolean fillTall) {
        int[] panel = panel(home);
        if (panel[0] == 1170 && panel[1] == 2532 || panel[0] % 3 != 0 || panel[1] % 3 != 0)
            return new PhoneDisplay(requested, quality, saving, shortSide, longSide, navigation, fillTall);
        int[] inner = twoPanels(home) ? DEFAULT_INNER : new int[]{0, 0};
        // Two panels: 3 a point, whatever the choice (only --phone-display asks for another).
        return new PhoneDisplay(panel, inner, inner[0] > 0 ? 3 : quality, saving);
    }

    /** Whether the phone root under `home` is one of two panels (iPhone19,4). */
    static boolean twoPanels(java.io.File home) {
        return java.util.Arrays.equals(panel(home), DEFAULT_PANEL);
    }

    /** The root's panel in pixels, from the identity the firmware's preparation wrote (kernel/identity.cpp). */
    static int[] panel(java.io.File home) {
        int w = 0, h = 0;
        java.util.List<String> lines;
        try {
            lines = java.nio.file.Files.readAllLines(
                    new java.io.File(home, "root/System/Library/Caches/idroid/identity").toPath());
        } catch (java.io.IOException | RuntimeException e) {
            return DEFAULT_PANEL;
        }
        for (String line : lines) {
            try {
                if (line.startsWith("panel_width=")) w = Integer.parseInt(line.substring(12).trim());
                else if (line.startsWith("panel_height=")) h = Integer.parseInt(line.substring(13).trim());
            } catch (NumberFormatException ignored) {
                return DEFAULT_PANEL;
            }
        }
        return w > 0 && h > 0 ? new int[]{w, h} : DEFAULT_PANEL;
    }

    /** How an Auto width choice relates to the host panel's physical dimensions. */
    enum AutoFit { NATIVE, FITS, MIN_WIDTH, FALLBACK }

    /**
     * Picks the largest stock-or-smaller width (<= 390 pt) whose rendered pixels fit within the
     * host panel's short side so iOS does not supersample above the physical screen (e.g. 360 pt
     * -> 1080x2340@3 on 1080p phones instead of 1170x2538@3). When no supported width fits at the
     * selected scale (e.g. 720p at 3x), falls back to the smallest supported width (320 pt) while
     * preserving the caller's quality choice; {@link #autoFit()} identifies that fallback.
     * Falls back to 390 pt when panel dimensions are unknown or non-phone aspect (tablets / foldables).
     */
    static int autoPoints(int shortSide, int longSide, int scale) {
        return autoPoints(shortSide, longSide, scale, false);
    }

    static int autoPoints(int shortSide, int longSide, int scale, boolean fillTall) {
        if (!phoneAspect(shortSide, longSide, fillTall) || scale <= 0) return 390;
        int best = WIDTHS[0];
        for (int w : WIDTHS) {
            if (w <= 390 && w * scale <= shortSide) best = w;
        }
        return best;
    }

    private static boolean phoneAspect(int shortSide, int longSide, boolean fillTall) {
        if (shortSide <= 0 || longSide <= 0) return false;
        float ratio = (float) longSide / shortSide;
        return ratio >= 844f / 390 && ratio <= (fillTall ? TALL_MAX : 21f / 9);
    }

    /** The gesture bar sits in a phone-shaped panel whose layout can use the space above it.
     * Immersive includes a panel above {@link #TALL_MAX}; the ceiling is applied after the inset. */
    private static boolean navigationRoom(int shortSide, int longSide, int navigation, boolean fillTall) {
        if (shortSide <= 0 || navigation <= 0 || navigation >= longSide) return false;
        float ratio = (float) longSide / shortSide;
        if (ratio < 844f / 390) return false;
        return fillTall || ratio <= 21f / 9;
    }

    /**
     * The camera hole in the middle of the panel's top edge as "centre,width,height" in the
     * guest's points, the centre from the top; or null: there is none, or a picture of this shape
     * does not reach the panel's top edge. The hole and the panel are in the same pixels, turned
     * by `turns` quarters (Display.getRotation); `navigation` of them at the panel's bottom edge
     * are Android's bar. A hole that reaches the edge is a drop, or reported up to it: the
     * camera is the round end of it.
     */
    static String cameraHole(int width, int height, int scale, int navigation, int turns,
            int panelWidth, int panelHeight, float left, float top, float right, float bottom) {
        if (turns > 0) {
            return cameraHole(width, height, scale, navigation, turns - 1, panelHeight, panelWidth,
                    panelHeight - bottom, left, panelHeight - top, right);
        }
        if (width <= 0 || height <= 0 || scale <= 0 || panelWidth <= 0 || panelHeight <= panelWidth) return null;
        // PanelView fits the picture into the area above the bar, in the middle of it.
        int area = panelHeight - navigation;
        if (area <= 0) return null;
        float ratio = Math.min((float) panelWidth / width, (float) area / height);
        float point = scale * ratio;
        // Heights are even in points: up to two of them stay black; a phone above a navigation bar
        // may leave at most the same seam on the sides. Pillarboxed tablets and foldables stay stock.
        if (area - height * ratio > 2 * point || panelWidth - width * ratio > 2 * point) return null;
        float across = right - left;
        if (top <= 0) top = Math.max(0, bottom - across);
        if (across <= 0 || across > panelWidth * 0.3f || bottom <= top
                || bottom > panelHeight * 0.08f
                // The guest puts the island in the middle: it still covers a hole two points off.
                || Math.abs((left + right) / 2 - panelWidth / 2f) > 2 * point) return null;
        return String.format(java.util.Locale.ROOT, "%.2f,%.2f,%.2f",
                (top + bottom) / 2 / point, across / point, (bottom - top) / point);
    }

    String spec() { return mode() + "@" + scale; }

    /** Below the stock aspect the kernel cannot reduce the guest height any further.
     * Fill a remaining seam of at most one stock point per side above the navigation bar. */
    static boolean navigationSeam(int width, int height, float fittedWidth) {
        return width > 0 && height > width && height < width * (844f / 390)
                && fittedWidth < width && (width - fittedWidth) * 0.5f <= width / 390f;
    }

    /**
     * Whether a picture of `aspect` (as it is held) is one of the two-panel iPhone's and all but
     * the view's shape. UIKit knows those panels only at their own sizes, so the guest cannot be
     * given the host's shape as a tall phone's is; a stretch of under 1% takes the bars away.
     */
    static boolean panelSeam(int width, int height, float aspect) {
        if (width <= 0 || height <= 0 || !(aspect > 0)) return false;
        float shape = Math.min(aspect, 1 / aspect);
        boolean own = false;
        for (int[] p : new int[][] {DEFAULT_PANEL, DEFAULT_INNER})
            own |= Math.abs(shape - (float) p[0] / p[1]) < 1e-4f;
        return own && Math.abs(width / (height * aspect) - 1) < 0.01f;
    }

    /** View pixels to drawing pixels on one axis, including a surface still at its old size. */
    static float surfaceScale(int view, int surface) {
        return view > 0 && surface > 0 && view != surface ? (float) surface / view : 1f;
    }

    /** Snap an initial contact at the host rim to the corresponding edge of a 1:1 frame. */
    static float snapToHostRim(float y, int hostHeight, float top, float bottom, float band) {
        if (y >= hostHeight - band) return bottom;
        if (y <= band) return top;
        return y;
    }

    private static final class Args {
        boolean panel, display;
        String spec;
    }

    private static Args scan(java.util.List<String> args) {
        Args found = new Args();
        // Read options as kernel/main.cpp does: up to the guest executable, each with its
        // values. A value that looks like an option (--only --panel) is not one.
        for (int i = 0; i < args.size(); ) {
            String option = args.get(i++);
            if (option == null || !option.startsWith("-")) break;
            int width = BootStats.optionWidth(option);
            if (width == 1) continue;
            if (i + width - 1 > args.size()) {
                if ("--phone-display".equals(option)) throw new IllegalArgumentException("Invalid --phone-display");
                break;
            }
            if (width > 2) {
                i += width - 1;
                continue;
            }
            String value = args.get(i++);
            if ("--panel".equals(option)) found.panel = true;
            else if ("--phone-display".equals(option)) {
                found.display = true;
                found.spec = value;
            }
        }
        return found;
    }

    /** Whether args gives the screen's size as --panel, which leaves no PhoneDisplay to know it by. */
    static boolean panel(java.util.List<String> args) {
        return scan(args).panel;
    }

    /** Whether args carries a real --phone-display option before the guest executable. */
    static boolean overrides(java.util.List<String> args) {
        return scan(args).display;
    }

    PhoneDisplay effective(java.util.List<String> args) {
        Args found = scan(args);
        if (!found.display) return found.panel ? null : standard() ? null : this;
        if (own) {
            for (int s = 2; s <= 3; s++) {
                PhoneDisplay candidate = new PhoneDisplay(new int[]{width / scale * 3, height / scale * 3},
                        new int[]{innerWidth, innerHeight}, s, false);
                if (candidate.spec().equals(found.spec)) return candidate;
            }
            throw new IllegalArgumentException("Invalid --phone-display");
        }
        for (int w : WIDTHS) for (int s = 2; s <= 3; s++) {
            PhoneDisplay candidate = new PhoneDisplay(w, s);
            if (candidate.spec().equals(found.spec)) return candidate;
            candidate = new PhoneDisplay(w, s, false, shortSide, longSide);
            if (candidate.spec().equals(found.spec)) return candidate;
            if (fillTall) {
                candidate = new PhoneDisplay(w, s, false, shortSide, longSide, 0, true);
                if (candidate.spec().equals(found.spec)) return candidate;
            }
            if (usableHeight != longSide) {
                candidate = new PhoneDisplay(w, s, false, shortSide, longSide, longSide - usableHeight);
                if (candidate.spec().equals(found.spec)) return candidate;
                if (fillTall) {
                    candidate = new PhoneDisplay(w, s, false, shortSide, longSide,
                            longSide - usableHeight, true);
                    if (candidate.spec().equals(found.spec)) return candidate;
                }
            }
        }
        throw new IllegalArgumentException("Invalid --phone-display");
    }

    // MobileGestalt saves the scale from /chosen across boots, even when the panel
    // has changed. Drop just its generated cache before launchd starts any clients.
    static boolean refreshScale(java.io.File root, int previous, int scale) {
        if (previous == scale) return true;
        java.io.File cache = new java.io.File(root, "private/var/containers/Shared/SystemGroup/"
                + "systemgroup.com.apple.mobilegestaltcache/Library/Caches/com.apple.MobileGestalt.plist");
        return cache.delete() || !cache.exists();
    }

    /** Whether the choice of pixels a point applies: not to a root of two panels (of). */
    boolean scalable() { return innerWidth == 0; }

    boolean standard() { return own ? scale == 3 : (width == 1170 && height == 2532); }

    /** Whether the iPhone's resolution matches the available portrait area. */
    boolean nativeFit() { return shortSide > 0 && width == shortSide && height == usableHeight; }

    /**
     * Classifies how an Auto width relates to the host panel: exact 1:1 native fit, fitting inside
     * the available portrait area, falling back to the smallest supported width (320 pt) because no
     * supported width fits a phone panel at the chosen scale, or falling back to stock 390 pt for
     * unknown or non-phone aspect panels. The generic fallback also covers a stock aspect
     * taller than the available area above the navigation bar.
     */
    AutoFit autoFit() {
        if (!phoneAspect(shortSide, longSide, fillTall)) return AutoFit.FALLBACK;
        if (nativeFit()) return AutoFit.NATIVE;
        if (shortSide > 0 && usableHeight > 0 && width <= shortSide && height <= usableHeight) {
            return AutoFit.FITS;
        }
        // phoneAspect above already applied the Immersive ceiling, so the smallest width on a
        // narrow panel between 21:9 and 22.5:9 is still the smallest-width case.
        if (points == WIDTHS[0]) return AutoFit.MIN_WIDTH;
        return AutoFit.FALLBACK;
    }
    String mode() { return width + "x" + height; }

    /** The largest picture the guest draws: the GPU host's window (its --mode). */
    String largest() {
        return innerWidth * innerHeight > width * height ? innerWidth + "x" + innerHeight : mode();
    }

    /**
     * The GPU host's options for the pictures: its window's size (--mode), and the other panel's
     * of a two-panel iPhone (--other-mode), so that the window follows the panel in use.
     */
    String[] hostModes() {
        if (innerWidth <= 0 || innerHeight <= 0) return new String[]{"--mode", mode()};
        String other = largest().equals(mode()) ? innerWidth + "x" + innerHeight : mode();
        return new String[]{"--mode", largest(), "--other-mode", other};
    }
}
