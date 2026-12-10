package com.re5.recompiled;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

/** A leitura da saída do scripts/device_builder.py (linhas "@@"). */
public class BuildProgressTest {
    @Test
    public void etapasAvancamOTotal() {
        BuildProgress p = new BuildProgress();
        assertEquals(0, p.permille());
        assertTrue(p.feed("@@etapa conferir 0"));
        assertEquals(0, p.permille());
        p.feed("@@etapa catalogo 0.0000");
        int cat = p.permille();
        p.feed("@@etapa lift 0.5000");
        int lift = p.permille();
        p.feed("@@etapa compilar 1.0000");
        int comp = p.permille();
        assertTrue(cat < lift && lift < comp && comp < 1000);
        assertEquals(4, p.stepIndex());
    }

    @Test
    public void pesosSomamUm() {
        double s = 0;
        for (double w : BuildProgress.WEIGHTS) s += w;
        assertEquals(1.0, s, 1e-9);
        assertEquals(BuildProgress.STEPS.length, BuildProgress.WEIGHTS.length);
    }

    @Test
    public void okTerminaEmMil() {
        BuildProgress p = new BuildProgress();
        p.feed("@@etapa ligar 0");
        assertTrue(p.feed("@@ok /data/x/re5pack/libre5.so"));
        assertEquals(1000, p.permille());
        assertEquals("/data/x/re5pack/libre5.so", p.result);
        assertNull(p.error);
    }

    @Test
    public void erroGuardaAMensagem() {
        BuildProgress p = new BuildProgress();
        p.feed("@@erro falta espaço: a geração precisa de uns 4 GB livres");
        assertEquals("falta espaço: a geração precisa de uns 4 GB livres", p.error);
    }

    @Test
    public void logNaoMexeNoProgresso() {
        BuildProgress p = new BuildProgress();
        p.feed("@@etapa lift 0.25");
        int antes = p.permille();
        assertFalse(p.feed("Traduzindo em 2 processos..."));
        assertEquals(antes, p.permille());
        assertEquals("Traduzindo em 2 processos...", p.lastLog);
    }

    @Test
    public void linhasEstranhasSaoIgnoradas() {
        BuildProgress p = new BuildProgress();
        assertFalse(p.feed("@@"));
        assertFalse(p.feed("@@desconhecido x"));
        assertTrue(p.feed("@@etapa lift nao-e-numero"));
        assertEquals(0.0, p.stepFraction, 0);
        assertFalse(p.feed(null));
    }
}
