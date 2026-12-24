// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

import dev.idroid.panel.CameraSelection.Request;

public final class CameraSelectionTest {
    private static CameraSelection<String> scan(Request request, String... ids) {
        CameraSelection<String> cameras = new CameraSelection<>(request);
        for (String id : ids) {
            boolean front = id.startsWith("front");
            boolean wide = id.contains("wide");
            if (!cameras.needs(front, wide) || id.endsWith("unusable")) continue;
            cameras.add(id, front, wide);
            if (cameras.complete()) break;
        }
        return cameras;
    }

    public static void main(String[] args) {
        String[] ids = {"back", "front", "wide-unusable", "back2", "wide", "wide2"};
        CameraSelection<String> inventory = scan(Request.INVENTORY, ids);
        if (!"back".equals(inventory.back) || !"front".equals(inventory.front) || !"wide".equals(inventory.wide))
            throw new AssertionError("a later logical camera must supply only the ultra wide lens");
        if (!inventory.back.equals(scan(Request.BACK, ids).selected())
                || !inventory.front.equals(scan(Request.FRONT, ids).selected())
                || !inventory.wide.equals(scan(Request.WIDE, ids).selected())
                || !inventory.wide.equals(scan(Request.PREFER_WIDE, ids).selected()))
            throw new AssertionError("live source disagrees with guest inventory");

        CameraSelection<String> logical = scan(Request.INVENTORY, "wide", "back", "front");
        if (!"wide".equals(logical.back) || !"wide".equals(logical.wide))
            throw new AssertionError("one logical camera may serve both rear lenses");
        String[] ordinary = {"front-wide", "back", "wide-unusable"};
        if (scan(Request.WIDE, ordinary).selected() != null)
            throw new AssertionError("no rear ultra wide");
        if (!"back".equals(scan(Request.PREFER_WIDE, ordinary).selected()))
            throw new AssertionError("stale preference must fall back to ordinary rear camera");

        // What Android asks for (mount) is what the app and then iOS turn a portrait frame by.
        for (int mount = 0; mount < 360; mount += 90)
            for (int lens = 0; lens < 4; lens++) {
                boolean front = (lens & 1) != 0, twoPanels = (lens & 2) != 0;
                int ios = front && twoPanels ? 270 : 90;
                if ((CameraSelection.guestRotation(mount, front, twoPanels) + ios) % 360 != mount)
                    throw new AssertionError("frame not upright: mount " + mount + " front " + front
                            + " two panels " + twoPanels);
            }
    }
}
