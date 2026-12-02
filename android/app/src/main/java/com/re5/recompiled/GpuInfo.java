package com.re5.recompiled;

import android.os.Build;

import java.io.BufferedReader;
import java.io.File;
import java.io.InputStreamReader;
import java.util.Locale;
import java.util.concurrent.TimeUnit;

/**
 * Família da GPU do aparelho (Adreno ou Mali), para os ajustes da tela de configurações
 * (driver Vulkan customizado e Modo Turbo, só Adreno). Quem decide, em ordem:
 * <ol>
 *   <li>{@code ro.hardware.vulkan}: o nome do driver Vulkan que o Android carrega ("adreno", "mali",
 *       "powervr"...). É a fonte mais confiável, pois é o mesmo nome que o libvulkan usa para achar o .so;</li>
 *   <li>o nó do kernel ({@code /dev/kgsl-3d0} = Adreno, {@code /dev/mali0} = Mali);</li>
 *   <li>o nome do SoC, só como desempate.</li>
 * </ol>
 */
final class GpuInfo {
    private GpuInfo() {}

    private static String halCache;

    private static String soc() {
        String soc = (Build.VERSION.SDK_INT >= 31 && Build.SOC_MANUFACTURER != null) ? Build.SOC_MANUFACTURER : "";
        String model = (Build.VERSION.SDK_INT >= 31 && Build.SOC_MODEL != null) ? Build.SOC_MODEL : "";
        String hw = Build.HARDWARE != null ? Build.HARDWARE : "";
        return (soc + " " + model + " " + hw).toLowerCase(Locale.ROOT);
    }

    /** Valor de {@code ro.hardware.vulkan} ("" se o aparelho não o define ou o getprop falhou). */
    static synchronized String vulkanHal() {
        if (halCache != null) return halCache;
        String v = "";
        try {
            Process p = new ProcessBuilder("getprop", "ro.hardware.vulkan").redirectErrorStream(true).start();
            try (BufferedReader r = new BufferedReader(new InputStreamReader(p.getInputStream()))) {
                String line = r.readLine();
                if (line != null) v = line.trim().toLowerCase(Locale.ROOT);
            }
            if (!p.waitFor(2, TimeUnit.SECONDS)) p.destroy();
        } catch (Exception ignored) {
        }
        halCache = v.length() > 32 ? "" : v;
        return halCache;
    }

    static boolean isAdreno() {
        String hal = vulkanHal();
        if (!hal.isEmpty()) return hal.equals("adreno");
        if (new File("/dev/kgsl-3d0").exists()) return true;
        String s = soc();
        return s.contains("qti") || s.contains("qualcomm") || s.contains("qcom")
                || s.contains(" sm") || s.contains(" sdm") || s.contains(" qcs");
    }

    static boolean isMali() {
        String hal = vulkanHal();
        if (!hal.isEmpty()) return hal.equals("mali");
        if (isAdreno()) return false;
        if (new File("/dev/mali0").exists() || new File("/dev/mali").exists()) return true;
        String s = soc();
        /* Exynos 2200+ (Xclipse/AMD) e MediaTek com PowerVR existem: sem o nó, só o Tensor é certo. */
        return s.contains("tensor") || s.contains("google");
    }

    /** Uma linha com o que foi detectado (para a tela de configurações e para o relato de problemas). */
    static String describe() {
        String family = isAdreno() ? "Adreno" : isMali() ? "Mali" : "?";
        String hal = vulkanHal();
        return family + " (ro.hardware.vulkan=" + (hal.isEmpty() ? "-" : hal) + ", " + soc().trim() + ")";
    }
}
