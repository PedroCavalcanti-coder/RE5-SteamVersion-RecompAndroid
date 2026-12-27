package com.re5.recompiled;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

/**
 * A pasta do jogo costuma vir do PC com o config.ini (gráficos, threads) e o re5_port.ini (IA, Ajustes do Port) de lá.
 * No celular o jogo tem que começar com o padrão dele: na primeira vez que este aparelho vê a pasta, os dois são guardados
 * ao lado com o final ".origem" e o jogo recria os seus. O save não é tocado.
 *
 * re5_config.id, na pasta do jogo, guarda de que aparelho são as configurações. Sem classes do Android: ConfigOriginTest.
 */
final class ConfigOrigin {
    static final String MARKER = "re5_config.id", KEEP = ".origem";
    static final String GAME_INI = "user/drive_c/Users/Player/Documents/CAPCOM/RESIDENT EVIL 5/config.ini", PORT_INI = "re5_port.ini";

    private ConfigOrigin() {}

    /** "id=" do re5_lan.ini, na faixa que o runtime sorteia (steam_lan.c, RE5_LAN_ID_MIN); 0 se não há um válido. */
    static long iniId(String text) {
        for (String l : text.split("\\r?\\n")) {
            int eq = l.indexOf('=');
            if (eq < 0 || !l.substring(0, eq).trim().equalsIgnoreCase("id")) continue;
            try {
                long id = Long.parseLong(l.substring(eq + 1).trim());
                return id >= 100000L && id <= 999999L ? id : 0;
            } catch (NumberFormatException e) {
                return 0;
            }
        }
        return 0;
    }

    /**
     * Chamar antes de ler qualquer uma das duas. upgrade: o app já rodava neste aparelho antes de existir o marcador, então as
     * configurações são do jogador e ficam. Devolve true se começou do zero.
     */
    static boolean ensure(File gameDir, String device, boolean upgrade) {
        if (device == null || device.isEmpty() || !gameDir.isDirectory()) return false;
        File marker = new File(gameDir, MARKER);
        try {
            if (marker.isFile() && new String(Files.readAllBytes(marker.toPath()), StandardCharsets.UTF_8).trim().equals(device))
                return false;
        } catch (java.io.IOException ignored) {}
        boolean changed = !upgrade && reset(gameDir);
        try (FileOutputStream out = new FileOutputStream(marker)) {
            out.write(device.getBytes(StandardCharsets.UTF_8));
        } catch (java.io.IOException ignored) {}
        return changed;
    }

    /** Guarda as duas configurações com ".origem" (só a última cópia fica); o jogo cria novas ao abrir. */
    static boolean reset(File gameDir) {
        boolean any = false;
        for (String n : new String[]{GAME_INI, PORT_INI}) {
            File f = new File(gameDir, n);
            if (!f.isFile()) continue;
            try {
                Files.move(f.toPath(), new File(gameDir, n + KEEP).toPath(), StandardCopyOption.REPLACE_EXISTING);
                any = true;
            } catch (java.io.IOException ignored) {}
        }
        return any;
    }
}
