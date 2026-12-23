// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

import android.content.Context;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.SystemClock;

/**
 * Streams a foldable's hardware hinge angle (Android API 30+ {@link Sensor#TYPE_HINGE_ANGLE})
 * to ikernel as {@code IDFD} reports, falling back to discrete cover/inner posture updates on
 * devices without a hinge sensor.
 */
final class FoldSensor implements SensorEventListener {
    static final int POSTURE_CLOSED = 0, POSTURE_HALF = 1, POSTURE_FLAT = 2;
    static final int FLAG_LIVE = PanelLink.FOLD_LIVE;
    static final int FLAG_MOVING = PanelLink.FOLD_MOVING;

    private static final int REPORT_US = 16_666;
    private static final long SETTLE_DELAY_MS = 150;

    static final class Sample {
        final long nanos;
        final int posture;
        final float angle;
        final float velocity;
        final int flags;
        final boolean important;

        Sample(long nanos, int posture, float angle, float velocity, int flags, boolean important) {
            this.nanos = nanos;
            this.posture = posture;
            this.angle = angle;
            this.velocity = velocity;
            this.flags = flags;
            this.important = important;
        }
    }

    /**
     * Pure state machine kept free of Android runtime calls for JVM unit testing.
     * Callers synchronize externally.
     */
    static final class State {
        static final float FLAT_ENTER_DEG = 135f;
        static final float FLAT_EXIT_DEG = 115f;
        static final float OPEN_MIN_DEG = 15f;
        // A phone opened all the way does not read 180: one's hinge goes between 178 and 179 as it
        // lies there. iOS takes that for a phone a little closed and moves what it shows away from
        // the fold, the Home Screen's two pages apart, which then jump with every drag.
        static final float OPEN_FULL_ENTER_DEG = 177f;
        static final float OPEN_FULL_EXIT_DEG = 174f;
        static final float DEADBAND_DEG = 0.5f;
        static final long MIN_INTERVAL_NS = 16_000_000L;
        static final float MAX_VELOCITY_DEG_S = 720f;

        private boolean largeScreen;
        private boolean hasScreen;
        private boolean hasAngle;
        private float lastRawAngle;
        private long lastRawNs;
        private int lastSentPosture = -1;
        private float lastSentAngle;
        private long lastSentNs;
        private boolean moving;
        private float latestOpenAngle;
        private int latestOpenPosture;
        private float smoothedVelocity;

        boolean isMoving() {
            return moving;
        }

        Sample onScreenChanged(boolean large, long nowNs) {
            largeScreen = large;
            hasScreen = true;
            moving = false;
            smoothedVelocity = 0f;
            if (!large) {
                if (lastSentPosture == POSTURE_CLOSED && lastSentAngle == 0f) return null;
                lastSentPosture = POSTURE_CLOSED;
                lastSentAngle = 0f;
                lastSentNs = nowNs;
                return new Sample(nowNs, POSTURE_CLOSED, 0f, 0f, 0, true);
            }
            if (!hasAngle || lastRawAngle < 1f) {
                if (lastSentPosture == POSTURE_FLAT && lastSentAngle == 180f) return null;
                lastSentPosture = POSTURE_FLAT;
                lastSentAngle = 180f;
                lastSentNs = nowNs;
                return new Sample(nowNs, POSTURE_FLAT, 180f, 0f, 0, true);
            }
            float angle = Math.max(lastRawAngle, OPEN_MIN_DEG);
            int posture = classifyOpenPosture(angle, lastSentPosture);
            if (lastSentPosture == posture && Math.abs(angle - lastSentAngle) < 0.01f) return null;
            lastSentPosture = posture;
            lastSentAngle = angle;
            lastSentNs = nowNs;
            return new Sample(nowNs, posture, angle, 0f, FLAG_LIVE, true);
        }

        Sample onHingeAngle(float rawAngleDeg, long nanos) {
            if (!Float.isFinite(rawAngleDeg)) return null;
            float clamped = Math.max(0f, Math.min(180f, rawAngleDeg));
            boolean wasFull = hasAngle && lastRawAngle == 180f;
            if (clamped >= (wasFull ? OPEN_FULL_EXIT_DEG : OPEN_FULL_ENTER_DEG)) clamped = 180f;
            if (hasAngle && nanos > lastRawNs) {
                float dt = (nanos - lastRawNs) * 1e-9f;
                if (dt >= 0.001f && dt <= 0.5f) {
                    float inst = Math.max(-MAX_VELOCITY_DEG_S,
                            Math.min(MAX_VELOCITY_DEG_S, (clamped - lastRawAngle) / dt));
                    smoothedVelocity = moving ? (0.5f * smoothedVelocity + 0.5f * inst) : inst;
                } else if (dt > 0.5f) {
                    smoothedVelocity = 0f;
                }
            }
            hasAngle = true;
            lastRawAngle = clamped;
            lastRawNs = nanos;
            if (!hasScreen || !largeScreen) return null;

            float angle = Math.max(clamped, OPEN_MIN_DEG);
            int posture = classifyOpenPosture(angle, lastSentPosture);
            boolean postureChanged = posture != lastSentPosture;
            if (!postureChanged && Math.abs(angle - lastSentAngle) < DEADBAND_DEG) return null;

            latestOpenAngle = angle;
            latestOpenPosture = posture;
            boolean starting = !moving;
            if (!postureChanged && !starting && lastSentNs != 0
                    && nanos > lastSentNs && (nanos - lastSentNs) < MIN_INTERVAL_NS) {
                return null;
            }
            moving = true;
            lastSentPosture = posture;
            lastSentAngle = angle;
            lastSentNs = nanos;
            return new Sample(nanos, posture, angle, smoothedVelocity,
                    FLAG_LIVE | FLAG_MOVING, postureChanged || starting);
        }

        Sample onSettle(long nowNs) {
            if (!moving) return null;
            moving = false;
            smoothedVelocity = 0f;
            if (!largeScreen) return null;
            lastSentPosture = latestOpenPosture;
            lastSentAngle = latestOpenAngle;
            lastSentNs = nowNs;
            return new Sample(nowNs, latestOpenPosture, latestOpenAngle, 0f, FLAG_LIVE, true);
        }

        private static int classifyOpenPosture(float angle, int currentPosture) {
            if (currentPosture == POSTURE_FLAT) {
                return angle < FLAT_EXIT_DEG ? POSTURE_HALF : POSTURE_FLAT;
            }
            return angle >= FLAT_ENTER_DEG ? POSTURE_FLAT : POSTURE_HALF;
        }
    }

    private final SensorManager manager;
    private final Sensor hinge;
    private final State state = new State();
    private volatile PanelLink link;
    private HandlerThread thread;
    private Handler handler;
    private boolean listening;
    private final Runnable settleTask = this::settle;

    FoldSensor(Context context, PanelLink link) {
        this.link = link;
        SensorManager sm = (SensorManager) context.getSystemService(Context.SENSOR_SERVICE);
        manager = sm;
        hinge = sm != null && Build.VERSION.SDK_INT >= 30 ? sm.getDefaultSensor(Sensor.TYPE_HINGE_ANGLE) : null;
    }

    boolean hasHardwareSensor() {
        return hinge != null;
    }

    void setLink(PanelLink link) {
        this.link = link;
    }

    synchronized void start() {
        if (hinge == null || listening) return;
        if (thread == null) {
            thread = new HandlerThread("fold-sensor");
            thread.start();
            handler = new Handler(thread.getLooper());
        }
        listening = manager.registerListener(this, hinge, REPORT_US, handler);
    }

    synchronized void stop() {
        if (handler != null) handler.removeCallbacks(settleTask);
        if (listening && manager != null) manager.unregisterListener(this, hinge);
        listening = false;
        emit(state.onSettle(System.nanoTime()));
    }

    void quit() {
        stop();
        HandlerThread t;
        synchronized (this) {
            t = thread;
            thread = null;
            handler = null;
        }
        if (t != null) t.quitSafely();
    }

    synchronized void setLargeScreen(boolean large) {
        if (handler != null && !large) handler.removeCallbacks(settleTask);
        emit(state.onScreenChanged(large, System.nanoTime()));
    }

    private synchronized void settle() {
        emit(state.onSettle(System.nanoTime()));
    }

    private void emit(Sample s) {
        PanelLink target = link;
        if (s == null || target == null) return;
        target.fold(s.nanos, s.posture, s.angle, s.velocity, s.flags, s.important);
    }

    @Override
    public void onSensorChanged(SensorEvent e) {
        if (e.values == null || e.values.length == 0) return;
        long nanos = e.timestamp - (SystemClock.elapsedRealtimeNanos() - System.nanoTime());
        Sample s;
        boolean armSettle;
        synchronized (this) {
            s = state.onHingeAngle(e.values[0], nanos);
            armSettle = state.isMoving();
            if (handler != null) {
                handler.removeCallbacks(settleTask);
                if (armSettle) handler.postDelayed(settleTask, SETTLE_DELAY_MS);
            }
        }
        emit(s);
    }

    @Override
    public void onAccuracyChanged(Sensor sensor, int accuracy) {
    }
}
