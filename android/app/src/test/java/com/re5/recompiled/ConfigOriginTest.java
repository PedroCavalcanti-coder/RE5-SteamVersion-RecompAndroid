package com.re5.recompiled;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/** Pasta vinda do PC começa limpa no celular; a de quem já joga nele fica como está; o save nunca muda. */
public class ConfigOriginTest {
    @Rule public final TemporaryFolder tmp = new TemporaryFolder();
    private File dir, ini, port, save;

    private static void put(File f, String s) throws Exception {
        f.getParentFile().mkdirs();
        Files.write(f.toPath(), s.getBytes(StandardCharsets.UTF_8));
    }

    private static String get(File f) throws Exception { return new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8); }

    @Before
    public void pastaDoPc() throws Exception {
        dir = tmp.newFolder("game");
        ini = new File(dir, ConfigOrigin.GAME_INI);
        port = new File(dir, ConfigOrigin.PORT_INI);
        save = new File(dir, "user/drive_c/Users/Player/SteamCloud/21690/savedata.bin");
        put(ini, "Resolution=1920x1080");
        put(port, "[ai]\npreset=3");
        put(save, "SAVE");
    }

    @Test
    public void primeiraVezNoAparelhoComecaLimpo() throws Exception {
        assertTrue(ConfigOrigin.ensure(dir, "cel1", false));
        assertFalse(ini.exists());
        assertFalse(port.exists());
        assertEquals("Resolution=1920x1080", get(new File(dir, ConfigOrigin.GAME_INI + ConfigOrigin.KEEP)));
        assertEquals("SAVE", get(save));
        put(ini, "Resolution=640x360");   // o jogador escolheu no celular
        assertFalse(ConfigOrigin.ensure(dir, "cel1", false));
        assertEquals("Resolution=640x360", get(ini));
    }

    @Test
    public void quemJaJogavaNaoPerdeNada() throws Exception {
        assertFalse(ConfigOrigin.ensure(dir, "cel1", true));
        assertTrue(ini.exists() && port.exists());
        assertFalse(ConfigOrigin.ensure(dir, "cel1", false));
        assertTrue(ini.exists() && port.exists());
    }

    @Test
    public void pastaCopiadaParaOutroCelular() {
        ConfigOrigin.ensure(dir, "cel1", true);
        assertTrue(ConfigOrigin.ensure(dir, "cel2", false));
        assertFalse(ini.exists());
    }

    @Test
    public void semIdDoAparelhoNaoMexe() {
        assertFalse(ConfigOrigin.ensure(dir, "", false));
        assertTrue(ini.exists());
        assertFalse(new File(dir, ConfigOrigin.MARKER).exists());
    }

    @Test
    public void idDaVersaoAnterior() {
        assertEquals(424242L, ConfigOrigin.iniId("# comentario\r\nnome=Leon\r\nid = 424242\r\npais=BR\r\n"));
        assertEquals(0L, ConfigOrigin.iniId("nome=Leon\n"));
        assertEquals(0L, ConfigOrigin.iniId("id=12\n"));
        assertEquals(0L, ConfigOrigin.iniId("id=abc\n"));
    }

    @Test
    public void restaurarPeloBotao() {
        ConfigOrigin.ensure(dir, "cel1", true);
        assertTrue(ConfigOrigin.reset(dir));
        assertFalse(ini.exists());
        assertFalse(ConfigOrigin.reset(dir));
        assertTrue(save.exists());
    }
}
