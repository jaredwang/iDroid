// SPDX-License-Identifier: GPL-3.0-or-later
package dev.idroid.panel;

public final class PhoneDisplayTest {
    public static void main(String[] args) throws Exception {
        java.nio.file.Path root = java.nio.file.Files.createTempDirectory("phone-scale");
        java.nio.file.Path cache = root.resolve("private/var/containers/Shared/SystemGroup/"
                + "systemgroup.com.apple.mobilegestaltcache/Library/Caches/com.apple.MobileGestalt.plist");
        try {
            java.nio.file.Files.createDirectories(cache.getParent());
            for (int from : new int[]{0, 2, 3}) for (int to : new int[]{2, 3}) {
                java.nio.file.Files.write(cache, new byte[]{1});
                if (!PhoneDisplay.refreshScale(root.toFile(), from, to)
                        || java.nio.file.Files.exists(cache) != (from == to))
                    throw new AssertionError(from + " -> " + to);
            }
        } finally {
            for (java.nio.file.Path p = cache; p.startsWith(root); p = p.getParent())
                java.nio.file.Files.deleteIfExists(p);
        }
        // A root with its own panels (iPhone19,4's, the default without an identity file):
        // the same points at 2 or 3 pixels each, the GPU host's window the inner panel's.
        java.io.File none = new java.io.File(root.toFile(), "none");
        PhoneDisplay own = PhoneDisplay.of(none, 460, 3, false);
        if (!own.own || !own.standard() || !own.mode().equals("1398x2034") || !own.largest().equals("2007x2853")
                || own.effective(java.util.Collections.emptyList()) != null) throw new AssertionError("own 3");
        PhoneDisplay half = PhoneDisplay.of(none, 390, 2, false);
        if (half.standard() || !half.spec().equals("932x1356@2") || !half.largest().equals("1338x1902")
                || half.effective(java.util.Collections.emptyList()) != half) throw new AssertionError("own 2");
        PhoneDisplay saver = PhoneDisplay.of(none, 390, PhoneDisplay.AUTO, true);
        if (!saver.spec().equals("932x1356@2")) throw new AssertionError("own saving");
        if (!own.effective(java.util.Arrays.asList("--phone-display", "932x1356@2")).spec().equals("932x1356@2")
                || !half.effective(java.util.Arrays.asList("--phone-display", "1398x2034@3")).spec().equals("1398x2034@3"))
            throw new AssertionError("own override");
        try {
            own.effective(java.util.Arrays.asList("--phone-display", "780x1688@2"));
            throw new AssertionError("own takes no other phone's");
        } catch (IllegalArgumentException expected) { }
        java.nio.file.Path id = root.resolve("plus/root/System/Library/Caches/idroid/identity");
        java.nio.file.Files.createDirectories(id.getParent());
        java.nio.file.Files.write(id, "machine=iPhone14,8\npanel_width=1170\npanel_height=2532\n".getBytes("UTF-8"));
        try {
            PhoneDisplay plus = PhoneDisplay.of(root.resolve("plus").toFile(), 390, 2, false);
            if (plus.own || !plus.mode().equals("780x1688")) throw new AssertionError("iPhone 14 Plus");
        } finally {
            for (java.nio.file.Path p = id; p.startsWith(root) && !p.equals(root); p = p.getParent())
                java.nio.file.Files.deleteIfExists(p);
        }
        if (!new PhoneDisplay(-1, 0).standard()) throw new AssertionError();
        if (!new PhoneDisplay(390, 3).mode().equals("1170x2532")) throw new AssertionError();
        if (!new PhoneDisplay(390, 2).mode().equals("780x1688")) throw new AssertionError();
        PhoneDisplay stock = new PhoneDisplay(390, 3);
        if (stock.effective(java.util.Collections.emptyList()) != null) throw new AssertionError();
        if (!stock.effective(java.util.Arrays.asList("--phone-display", stock.spec(),
                "--phone-display", "780x1688@2")).mode().equals("780x1688")) throw new AssertionError();
        try {
            stock.effective(java.util.Arrays.asList("--phone-display", "123x456@2"));
            throw new AssertionError();
        } catch (IllegalArgumentException expected) { }
        for (int w : PhoneDisplay.WIDTHS) {
            PhoneDisplay fast = new PhoneDisplay(w, 2), full = new PhoneDisplay(w, 3);
            if (fast.height * 3 != full.height * 2 || fast.width * 3 != full.width * 2
                    || full.height % 2 != 0 || full.width % 2 != 0) throw new AssertionError(w);
            for (boolean saving : new boolean[]{false, true}) {
                PhoneDisplay auto = new PhoneDisplay(w, PhoneDisplay.AUTO, saving);
                if (auto.quality != PhoneDisplay.AUTO || !auto.spec().equals((saving ? fast : full).spec()))
                    throw new AssertionError(auto.spec());
                if (!new PhoneDisplay(w, 3, saving).spec().equals(full.spec())
                        || !new PhoneDisplay(w, 2, saving).spec().equals(fast.spec()))
                    throw new AssertionError("manual");
                if (auto.effective(java.util.Arrays.asList("--panel", "1170x2532@460")) != null)
                    throw new AssertionError("explicit panel");
                PhoneDisplay forced = saving ? full : fast;
                if (!auto.effective(java.util.Arrays.asList("--phone-display", forced.spec()))
                        .spec().equals(forced.spec())) throw new AssertionError("override");
                if ((auto.effective(java.util.Collections.emptyList()) == null) != (w == 390 && !saving))
                    throw new AssertionError("standard");
            }
            for (PhoneDisplay p : new PhoneDisplay[]{fast, full})
                System.out.println(p.mode() + "@" + p.scale);
        }
    }
}
