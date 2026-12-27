package com.re5.recompiled;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

/** Código compilado por outra versão do port é recusado: as correções estão nele. */
public class PackReleaseTest {
    private static PackManager.Pack pack(int abi, String release) {
        PackManager.Pack p = new PackManager.Pack();
        p.abi = abi;
        p.release = release;
        return p;
    }

    @Test
    public void soAMesmaVersaoVale() {
        assertFalse(PackManager.stale(pack(PackManager.ABI, PackManager.RELEASE)));
        assertTrue(PackManager.stale(pack(1, "")));                       // 0.2, 0.2.1 e 0.2.2
        assertTrue(PackManager.stale(pack(PackManager.ABI, "")));
        assertTrue(PackManager.stale(pack(PackManager.ABI, "0.2.2")));
    }

    @Test
    public void aMensagemDizAsDuasVersoes() {
        String m = PackManager.staleMessage(pack(1, "0.2.2"));
        assertTrue(m, m.contains("0.2.2") && m.contains(PackManager.RELEASE));
    }
}
