package com.re5.recompiled;

/**
 * Estilo "Xbox 360" dos controles na tela: cada botão do controle, no lugar em que fica no controle.
 * Sem classes do Android de propósito: o PadStyleTest confere a tabela (nenhum botão faltando, nenhum
 * por cima do outro nos formatos de tela comuns).
 *
 * Aqui nada alterna nem encadeia ações, ao contrário do estilo do RE5: o botão vale enquanto o dedo está nele,
 * como no controle de verdade.
 */
final class PadStyle {
    /** Pref "touch_style": "" = ícones do RE5 (padrão), "xbox" = controle do Xbox 360. */
    static final String PREF = "touch_style", XBOX = "xbox";

    static final int HOLD = 0, LT = 1, RT = 2, DPAD = 3, LSTICK = 4, RSTICK = 5;

    static final class Def {
        final String id, label, name;
        final int kind, bits, color;     // bits: XINPUT_GAMEPAD_*
        final float x, y, size;          // centro (fração da tela) e diâmetro (dp)

        Def(String id, String label, String name, int kind, int bits, int color, float x, float y, float size) {
            this.id = id;
            this.label = label;
            this.name = name;
            this.kind = kind;
            this.bits = bits;
            this.color = color;
            this.x = x;
            this.y = y;
            this.size = size;
        }
    }

    static final Def[] XBOX_360 = {
            new Def("xb_lt", "LT", "LT (mirar)", LT, 0, 0xFFFFFF, 0.07f, 0.13f, 56),
            new Def("xb_lb", "LB", "LB (faca)", HOLD, 0x0100, 0xFFFFFF, 0.17f, 0.13f, 56),
            new Def("xb_rb", "RB", "RB (mapa)", HOLD, 0x0200, 0xFFFFFF, 0.83f, 0.13f, 56),
            new Def("xb_rt", "RT", "RT (atirar)", RT, 0, 0xFFFFFF, 0.93f, 0.13f, 56),
            new Def("xb_stick", "", "Analógico esquerdo", LSTICK, 0, 0xFFFFFF, 0.13f, 0.50f, 124),
            new Def("xb_dpad", "", "Setas", DPAD, 0, 0xFFFFFF, 0.30f, 0.80f, 104),
            new Def("xb_rstick", "", "Analógico direito", RSTICK, 0, 0xFFFFFF, 0.70f, 0.80f, 112),
            new Def("xb_y", "Y", "Y (inventário)", HOLD, 0x8000, 0xFACC15, 0.87f, 0.375f, 52),
            new Def("xb_x", "X", "X (ação)", HOLD, 0x4000, 0x60A5FA, 0.81f, 0.50f, 52),
            new Def("xb_b", "B", "B (parceiro)", HOLD, 0x2000, 0xF87171, 0.93f, 0.50f, 52),
            new Def("xb_a", "A", "A (correr / recarregar)", HOLD, 0x1000, 0x4ADE80, 0.87f, 0.625f, 52),
            new Def("xb_back", "BACK", "Back", HOLD, 0x0020, 0xFFFFFF, 0.44f, 0.90f, 44),
            new Def("xb_start", "START", "Start (pausa)", HOLD, 0x0010, 0xFFFFFF, 0.56f, 0.90f, 44),
    };

    private PadStyle() {}

    static boolean isXbox(String pref) { return XBOX.equals(pref); }

    /**
     * Deflexão de um analógico: (dx, dy) do dedo ao centro, em pixels da tela (y para baixo), com zona morta radial e
     * curva. Devolve {x, y} do XInput (y para cima), dentro do círculo unitário.
     */
    static float[] stick(float dx, float dy, float radius, float dead, float curve) {
        float dist = (float) Math.sqrt(dx * dx + dy * dy);
        if (dist == 0 || radius <= 0) return new float[]{0, 0};
        float mag = Math.min(1f, dist / radius);
        if (mag < dead) return new float[]{0, 0};
        float out = Math.min(1f, (mag - dead) / (1f - dead));
        if (curve != 1f) out = (float) Math.pow(out, curve);
        return new float[]{dx / dist * out, -dy / dist * out};
    }
}
