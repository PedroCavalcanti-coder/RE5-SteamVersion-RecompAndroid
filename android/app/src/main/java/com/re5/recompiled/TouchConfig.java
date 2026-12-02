package com.re5.recompiled;

import android.content.Context;
import android.content.SharedPreferences;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.OutputStreamWriter;
import java.io.Writer;
import java.util.Locale;

/**
 * Passa o layout (prefs "re5_layout", feitas no editor) e as opções (prefs "re5_settings") dos
 * controles para o toque NATIVO do runtime, como arquivo de linhas "chave=valor"
 * (runtime/src/win32/touch_ui.c lê isto na primeira vez que usa o toque). O editor continua
 * no app (fora do jogo); o jogo em si não tem View nenhuma por cima.
 *
 * Os ids dos controles são os mesmos da {@link TouchControlsView}, e as posições padrão estão
 * no runtime: só vai para o arquivo o que o usuário mudou.
 */
final class TouchConfig {
    private static final String TAG = "TouchConfig";
    private static final String[] IDS = {"dpad", "stick", "fire", "partner", "inventory", "map", "action",
            "knife", "aim", "reload", "run", "switch", "pause", "menu_back", "menu_ok", "qturn"};

    private TouchConfig() {}

    static void export(Context ctx, File out) {
        SharedPreferences s = ctx.getSharedPreferences(ControlsOptions.PREFS, Context.MODE_PRIVATE);
        SharedPreferences l = ctx.getSharedPreferences("re5_layout", Context.MODE_PRIVATE);
        StringBuilder b = new StringBuilder("# gerado pelo app (TouchConfig); lido por runtime/src/win32/touch_ui.c\n");
        opt(b, "enabled", s.getBoolean("touch_enabled", true) ? 1f : 0f);
        opt(b, "opacity", s.getFloat("touch_opacity", 0.85f));
        opt(b, "scale", s.getFloat("touch_scale", 1.0f));
        opt(b, "look_sens", s.getFloat("touch_look_sens", 1.0f));
        opt(b, "invert_y", s.getBoolean("touch_invert_y", false) ? 1f : 0f);
        opt(b, "vibration", s.getBoolean("touch_vibration", true) ? 1f : 0f);
        opt(b, "menu_buttons", s.getBoolean("touch_menu_buttons", false) ? 1f : 0f);
        opt(b, "hide_with_pad", s.getBoolean("touch_autohide_pad", false) ? 1f : 0f);   // padrão: sempre visíveis
        opt(b, "stick_mode", s.getBoolean("touch_stick_fixed", false) ? 1f : 0f);
        opt(b, "stick_dead", s.getFloat("touch_stick_dead", 0.10f));
        opt(b, "stick_curve", s.getFloat("touch_stick_curve", 1.0f));
        opt(b, "stick_size", s.getFloat("touch_stick_size", 1.0f));
        for (String[] btn : ControlsOptions.BUTTONS)
            if (s.getBoolean("touch_hide_" + btn[0], false)) b.append("hide_").append(btn[0]).append("=1\n");
        for (String id : IDS) {
            // o editor sempre grava x, y e s juntos: só vai o que o usuário mexeu
            if (!(l.contains(id + "_x") && l.contains(id + "_y") && l.contains(id + "_s"))) continue;
            b.append(String.format(Locale.US, "%s=%.4f,%.4f,%.3f\n", id, l.getFloat(id + "_x", 0f),
                    l.getFloat(id + "_y", 0f), l.getFloat(id + "_s", 1f)));
        }
        try (Writer w = new OutputStreamWriter(new FileOutputStream(out), "UTF-8")) {
            w.write(b.toString());
        } catch (Exception e) {
            Log.w(TAG, "não gravou " + out + ": " + e);
        }
    }

    /** Grava o arquivo e manda o runtime relê-lo (editor de layout dentro do jogo). */
    static void exportAndReload(Context ctx, File out) {
        export(ctx, out);
        try {
            org.libsdl.app.SDLActivity.nativeTouchReload(out.getAbsolutePath());
        } catch (Throwable t) {
            Log.w(TAG, "nativeTouchReload: " + t);
        }
    }

    private static void opt(StringBuilder b, String k, float v) {
        b.append(String.format(Locale.US, "%s=%.3f\n", k, v));
    }
}
