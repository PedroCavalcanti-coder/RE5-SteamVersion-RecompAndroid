package com.re5.recompiled;

import android.os.VibrationEffect;
import android.os.Vibrator;

/**
 * Vibração com potência. Aparelhos com controle de amplitude usam a amplitude; os que não têm (muitos Samsung, e a
 * maioria dos controles por USB) ignoram a amplitude e vibram sempre no máximo, então a potência é imitada ligando e
 * desligando o motor em ciclos curtos (PWM): quanto menor a potência, menos tempo ligado em cada ciclo.
 */
final class Rumble {
    private static final int PERIOD_MS = 30;

    private Rumble() {}

    /** @param amp 1..255 (255 = máximo); @param ms duração total. */
    static void play(Vibrator v, int amp, long ms) {
        if (v == null || !v.hasVibrator()) return;
        amp = Math.max(1, Math.min(255, amp));
        ms = Math.max(20, ms);
        if (amp >= 250) {
            v.vibrate(VibrationEffect.createOneShot(ms, v.hasAmplitudeControl() ? 255 : VibrationEffect.DEFAULT_AMPLITUDE));
        } else if (v.hasAmplitudeControl()) {
            v.vibrate(VibrationEffect.createOneShot(ms, amp));
        } else {
            long on = Math.max(3, Math.round(PERIOD_MS * (amp / 255f))), off = PERIOD_MS - on;
            int n = (int) (ms / PERIOD_MS) + 1;
            long[] t = new long[n * 2 + 1];   // [espera, liga, desliga, liga, ...]
            for (int i = 0; i < n; i++) {
                t[1 + 2 * i] = on;
                t[2 + 2 * i] = off;
            }
            v.vibrate(VibrationEffect.createWaveform(t, -1));
        }
    }
}
