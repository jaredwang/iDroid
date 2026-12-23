// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

public final class FoldSensorTest {
    private static void check(boolean cond, String msg) {
        if (!cond) throw new AssertionError(msg);
    }

    private static void checkSample(FoldSensor.Sample s, int posture, float angle, int flags, boolean important, String msg) {
        check(s != null, msg + ": null sample");
        check(s.posture == posture, msg + ": posture=" + s.posture + " want " + posture);
        check(Math.abs(s.angle - angle) < 0.01f, msg + ": angle=" + s.angle + " want " + angle);
        check(s.flags == flags, msg + ": flags=" + s.flags + " want " + flags);
        check(s.important == important, msg + ": important=" + s.important + " want " + important);
    }

    public static void main(String[] args) {
        // 1. No hardware hinge sensor fallback.
        FoldSensor.State fallback = new FoldSensor.State();
        checkSample(fallback.onScreenChanged(false, 100), FoldSensor.POSTURE_CLOSED, 0f, 0, true, "fallback cover");
        check(fallback.onScreenChanged(false, 200) == null, "fallback duplicate cover ignored");
        checkSample(fallback.onScreenChanged(true, 300), FoldSensor.POSTURE_FLAT, 180f, 0, true, "fallback flat");
        check(fallback.onScreenChanged(true, 400) == null, "fallback duplicate flat ignored");

        // 2. Cover screen guard (TENT / OPENED_REVERSE / closed) suppresses inner panel switches,
        // while keeping the latest raw hinge angle ready for immediate use once large screen activates.
        FoldSensor.State s = new FoldSensor.State();
        checkSample(s.onScreenChanged(false, 1_000_000_000L), FoldSensor.POSTURE_CLOSED, 0f, 0, true, "initial cover");
        check(s.onHingeAngle(45f, 1_050_000_000L) == null, "cover ignores 45 deg");
        check(s.onHingeAngle(120f, 1_100_000_000L) == null, "cover ignores 120 deg");
        checkSample(s.onScreenChanged(true, 1_200_000_000L), FoldSensor.POSTURE_HALF, 120f, FoldSensor.FLAG_LIVE, true,
                "unfold adopts latest real angle");

        // 3. Continuous hinge motion, velocity estimation, and hysteresis (135 enter / 115 exit).
        FoldSensor.Sample m1 = s.onHingeAngle(100f, 1_300_000_000L);
        checkSample(m1, FoldSensor.POSTURE_HALF, 100f, FoldSensor.FLAG_LIVE | FoldSensor.FLAG_MOVING, true, "start moving");
        check(m1.velocity < 0f, "negative velocity expected on 120->100, got " + m1.velocity);

        // Jitter < 0.5 deg is ignored.
        check(s.onHingeAngle(100.3f, 1_320_000_000L) == null, "deadband ignores 0.3 deg jitter");

        // Rate-limited (< 16ms) intermediate tick with same posture is skipped.
        check(s.onHingeAngle(110f, 1_305_000_000L) == null, "rate limit skips <16ms tick");

        // After >= 16ms, intermediate sample emits as non-important sensor update.
        FoldSensor.Sample m2 = s.onHingeAngle(125f, 1_330_000_000L);
        checkSample(m2, FoldSensor.POSTURE_HALF, 125f, FoldSensor.FLAG_LIVE | FoldSensor.FLAG_MOVING, false, "live mid move");
        check(m2.velocity > 0f, "positive velocity expected, got " + m2.velocity);

        // Crossing 135 deg promotes posture -> FLAT and marks important even within 16ms.
        FoldSensor.Sample m3 = s.onHingeAngle(136f, 1_335_000_000L);
        checkSample(m3, FoldSensor.POSTURE_FLAT, 136f, FoldSensor.FLAG_LIVE | FoldSensor.FLAG_MOVING, true, "enter flat >= 135");

        // Hysteresis keeps FLAT at 120 deg (>= 115).
        FoldSensor.Sample m4 = s.onHingeAngle(120f, 1_360_000_000L);
        checkSample(m4, FoldSensor.POSTURE_FLAT, 120f, FoldSensor.FLAG_LIVE | FoldSensor.FLAG_MOVING, false, "hysteresis stays flat at 120");

        // Dropping below 115 transitions back to HALF.
        FoldSensor.Sample m5 = s.onHingeAngle(114f, 1_390_000_000L);
        checkSample(m5, FoldSensor.POSTURE_HALF, 114f, FoldSensor.FLAG_LIVE | FoldSensor.FLAG_MOVING, true, "exit flat < 115");
        check(m5.velocity < 0f, "negative velocity expected on closing, got " + m5.velocity);

        // 4. Open floor clamps < 15 deg to 15 deg while large screen is active.
        FoldSensor.Sample floor = s.onHingeAngle(5f, 1_420_000_000L);
        checkSample(floor, FoldSensor.POSTURE_HALF, 15f, FoldSensor.FLAG_LIVE | FoldSensor.FLAG_MOVING, false, "open floor 15 deg");

        // 5. Settle clears moving flag and zeroes velocity.
        FoldSensor.Sample settled = s.onSettle(1_600_000_000L);
        checkSample(settled, FoldSensor.POSTURE_HALF, 15f, FoldSensor.FLAG_LIVE, true, "settle finalizes gesture");
        check(settled.velocity == 0f, "settled velocity must be 0");
        check(s.onSettle(1_700_000_000L) == null, "duplicate settle ignored");

        // 6. Switching to large screen while hardware hinge angle still reads 0 falls back to FLAT (180),
        // then resumes live streaming once non-zero hinge samples arrive.
        FoldSensor.State zeroOpen = new FoldSensor.State();
        checkSample(zeroOpen.onScreenChanged(false, 2_000_000_000L), FoldSensor.POSTURE_CLOSED, 0f, 0, true, "zeroOpen cover");
        check(zeroOpen.onHingeAngle(0f, 2_050_000_000L) == null, "zeroOpen cover ignores 0 deg");
        checkSample(zeroOpen.onScreenChanged(true, 2_100_000_000L), FoldSensor.POSTURE_FLAT, 180f, 0, true,
                "zeroOpen unfold falls back to flat 180");
        FoldSensor.Sample liveResume = zeroOpen.onHingeAngle(160f, 2_200_000_000L);
        checkSample(liveResume, FoldSensor.POSTURE_FLAT, 160f, FoldSensor.FLAG_LIVE | FoldSensor.FLAG_MOVING, true,
                "zeroOpen resumes live streaming");

        // 7. A hinge that reads 178-179 with the phone all the way open is open: 180, and stays so
        // as it wavers, until it is really being closed.
        FoldSensor.State full = new FoldSensor.State();
        full.onScreenChanged(false, 3_000_000_000L);
        check(full.onHingeAngle(179f, 3_050_000_000L) == null, "full cover ignores 179 deg");
        checkSample(full.onScreenChanged(true, 3_100_000_000L), FoldSensor.POSTURE_FLAT, 180f, FoldSensor.FLAG_LIVE, true,
                "full unfold at 179 deg is 180");
        check(full.onHingeAngle(178f, 3_200_000_000L) == null, "full ignores 178 deg");
        check(full.onHingeAngle(179f, 3_300_000_000L) == null, "full ignores 179 deg");
        check(full.onHingeAngle(174f, 3_400_000_000L) == null, "full ignores 174 deg");
        checkSample(full.onHingeAngle(173f, 3_500_000_000L), FoldSensor.POSTURE_FLAT, 173f,
                FoldSensor.FLAG_LIVE | FoldSensor.FLAG_MOVING, true, "full closing at 173 deg");
        checkSample(full.onHingeAngle(176f, 3_600_000_000L), FoldSensor.POSTURE_FLAT, 176f,
                FoldSensor.FLAG_LIVE | FoldSensor.FLAG_MOVING, false, "full not again at 176 deg");
        checkSample(full.onHingeAngle(177f, 3_700_000_000L), FoldSensor.POSTURE_FLAT, 180f,
                FoldSensor.FLAG_LIVE | FoldSensor.FLAG_MOVING, false, "full again at 177 deg");
    }
}
