package com.re5.recompiled;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

import java.util.HashSet;
import java.util.Set;

/** Estilo Xbox 360 dos controles na tela: tabela completa, sem sobreposição, no lugar do controle de verdade. */
public class PadStyleTest {
    private static PadStyle.Def def(String id) {
        for (PadStyle.Def d : PadStyle.XBOX_360) if (d.id.equals(id)) return d;
        throw new AssertionError("falta " + id);
    }

    @Test
    public void todosOsBotoesUmaVez() {
        int bits = 0;
        Set<String> ids = new HashSet<>();
        int[] kinds = new int[6];
        for (PadStyle.Def d : PadStyle.XBOX_360) {
            assertTrue("id repetido " + d.id, ids.add(d.id));
            assertEquals("botão repetido " + d.id, 0, bits & d.bits);
            bits |= d.bits;
            kinds[d.kind]++;
        }
        assertEquals("A B X Y LB RB Start Back", 0xF330, bits);
        for (int k = PadStyle.LT; k <= PadStyle.RSTICK; k++) assertEquals(1, kinds[k]);
    }

    @Test
    public void nadaSeSobrepoeNemSaiDaTela() {
        float[][] screens = {{640, 360}, {720, 360}, {891, 411}, {960, 432}, {1024, 768}};   // dp: 16:9, 18:9, A54, 20:9, tablet
        for (float[] s : screens) {
            for (PadStyle.Def a : PadStyle.XBOX_360) {
                float ax = a.x * s[0], ay = a.y * s[1], ra = a.size / 2;
                assertTrue(a.id + " fora da tela " + s[0], ax >= ra && ay >= ra && ax <= s[0] - ra && ay <= s[1] - ra);
                for (PadStyle.Def b : PadStyle.XBOX_360) {
                    if (a == b) continue;
                    double d = Math.hypot(ax - b.x * s[0], ay - b.y * s[1]);
                    assertTrue(a.id + " sobre " + b.id + " em " + s[0] + "x" + s[1], d >= ra + b.size / 2);
                }
            }
        }
    }

    @Test
    public void posicoesDoControle360() {
        PadStyle.Def a = def("xb_a"), b = def("xb_b"), x = def("xb_x"), y = def("xb_y");
        assertTrue(y.y < x.y && x.y == b.y && b.y < a.y && x.x < a.x && a.x == y.x && a.x < b.x);
        assertTrue(def("xb_stick").y < def("xb_dpad").y && def("xb_stick").x < def("xb_dpad").x);   // analógico acima e por fora
        assertTrue(def("xb_rstick").x < x.x && def("xb_rstick").y > x.y);
        assertTrue(def("xb_lt").x < 0.5f && def("xb_lb").x < 0.5f && def("xb_rt").x > 0.5f && def("xb_rb").x > 0.5f);
        assertTrue(def("xb_back").x < def("xb_start").x);
    }

    @Test
    public void analogico() {
        float[] v = PadStyle.stick(0, -50, 50, 0.1f, 1f);   // dedo para cima = Y positivo no XInput
        assertEquals(0f, v[0], 1e-6f);
        assertEquals(1f, v[1], 1e-6f);
        v = PadStyle.stick(4, 0, 50, 0.1f, 1f);
        assertEquals(0f, v[0], 0f);
        v = PadStyle.stick(300, 300, 50, 0.1f, 1f);          // além da borda: preso ao círculo
        assertEquals(1.0, Math.hypot(v[0], v[1]), 1e-5);
        assertEquals(0f, PadStyle.stick(0, 0, 50, 0f, 1f)[0], 0f);
    }

    @Test
    public void preferencia() {
        assertTrue(PadStyle.isXbox("xbox"));
        assertFalse(PadStyle.isXbox(""));
        assertFalse(PadStyle.isXbox(null));
    }
}
