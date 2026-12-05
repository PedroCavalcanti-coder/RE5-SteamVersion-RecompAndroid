package com.re5.recompiled;

import android.content.Context;
import android.net.Uri;
import android.os.Build;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * Drivers Vulkan customizados (Turnip / Qualcomm, pacotes AdrenoTools) em
 * {@code files/gpu_drivers/<id>/} no armazenamento interno privado do app: o SELinux só deixa o
 * {@code dlopen} do AdrenoTools abrir arquivos dali. O gancho do AdrenoTools troca o driver pelo HAL do Vulkan, então
 * vale em Adreno (Turnip/Qualcomm) e também em Mali (drivers próprios para Mali; testado pelo usuário no A54 com emulador).
 *
 * <p>Esta classe guarda o que depende do Android (pastas, Uri, mensagens traduzidas); a leitura e a
 * validação do pacote estão em {@link DriverPackage}. O carregamento em si é nativo
 * (runtime/src/gfx/vk_loader.c) e fala com o app por um arquivo de status.
 *
 * <p>Arquivos de controle, todos em {@code files/}: {@code gpu_driver_status.txt} (escrito pelo
 * jogo: o que o carregador conseguiu fazer), {@code gpu_driver_pending.txt} (partida com driver
 * customizado em andamento: se sobrar na próxima, o jogo caiu) e {@code gpu_driver_blocked.txt}
 * (drivers desligados por isso). Arquivos, e não SharedPreferences, porque o jogo roda noutro
 * processo (":game") e o SharedPreferences não se atualiza entre processos.
 */
public final class GpuDriverManager {

    /** Preferência (re5_settings) com o id do driver escolhido; "" = driver do sistema. */
    static final String PREF_ID = "gfx_driver_id";

    private static final String DIR_NAME = "gpu_drivers";
    private static final String STATUS_FILE = "gpu_driver_status.txt";
    private static final String PENDING_FILE = "gpu_driver_pending.txt";
    private static final String BLOCKED_FILE = "gpu_driver_blocked.txt";

    /** Tempo de jogo com o driver, em ms, depois do qual a partida conta como estável (ver GameActivity). */
    static final long STABLE_AFTER_MS = 25_000L;

    private GpuDriverManager() {}

    public static final class DriverInfo {
        public final String id;
        public final String name;
        public final String driverVersion;
        public final String author;
        public final String description;
        public final String vendor;
        public final String libraryName;
        public final int minApi;
        public final File dir;

        DriverInfo(String id, DriverPackage.Meta m, File dir) {
            this.id = id;
            this.name = m.name;
            this.driverVersion = m.driverVersion;
            this.author = m.author;
            this.description = m.description;
            this.vendor = m.vendor;
            this.libraryName = m.libraryName;
            this.minApi = m.minApi;
            this.dir = dir;
        }

        public String displayLabel() {
            if (driverVersion == null || driverVersion.isEmpty()) return name;
            return name + " (" + driverVersion + ")";
        }

        /** Driver feito para GPU Adreno (Turnip, freedreno, Qualcomm)? Pelo nome, fabricante e biblioteca (vulkan.ad07xx.so). */
        public boolean forAdreno() {
            String s = (name + " " + vendor + " " + libraryName + " " + description).toLowerCase(java.util.Locale.ROOT);
            return s.contains("turnip") || s.contains("adreno") || s.contains("freedreno") || s.contains("qualcomm")
                    || s.matches("(?s).*vulkan\\.ad\\d+.*");
        }

        /**
         * null se o driver serve neste aparelho; senão o motivo. Um driver de Adreno numa Mali (ou o contrário) carrega,
         * mas não acha adaptador: o DXVK diz "No adapters found" e o jogo fecha logo ao iniciar.
         */
        public String incompatibleReason() {
            if (forAdreno() && !GpuInfo.isAdreno()) {
                return L.t("Este driver é para GPU Adreno (Qualcomm) e este aparelho não tem uma: ele não acharia a GPU e o jogo fecharia ao iniciar. ")
                        + L.t("Em GPU Mali use o driver do sistema.");
            }
            return null;
        }

        public String driverPathWithSlash() {
            String p = dir.getAbsolutePath();
            return p.endsWith("/") ? p : p + "/";
        }

        /** Pasta {@code redirect/} do pacote, se houver: o AdrenoTools redireciona os fopen() do driver para ela. */
        public String redirectDirOrNull() {
            File r = new File(dir, "redirect");
            return r.isDirectory() ? r.getAbsolutePath() : null;
        }
    }

    public static File driversRoot(Context ctx) {
        return new File(ctx.getFilesDir(), DIR_NAME);
    }

    /**
     * O gancho do AdrenoTools redireciona o carregamento do HAL do Vulkan ("vulkan.<gpu>.so") em qualquer GPU, sem root:
     * funciona em Adreno e em Mali (o A54 aceita driver trocado). O que muda é o pacote: um driver Adreno só serve a
     * Adreno, um driver Mali só a Mali. Se o driver não servir, o carregador nativo volta ao do sistema.
     */
    public static boolean supportedOnThisDevice() {
        return true;
    }

    // ------------------------------------------------------------------ lista, escolha, remoção

    public static List<DriverInfo> list(Context ctx) {
        File[] children = driversRoot(ctx).listFiles();
        if (children == null) return Collections.emptyList();
        List<DriverInfo> out = new ArrayList<>();
        for (File child : children) {
            if (!child.isDirectory() || child.getName().startsWith(".")) continue;
            DriverInfo info = readDriverDir(child.getName(), child);
            if (info != null) out.add(info);
        }
        Collections.sort(out, new Comparator<DriverInfo>() {
            @Override public int compare(DriverInfo a, DriverInfo b) {
                return a.name.compareToIgnoreCase(b.name);
            }
        });
        return out;
    }

    public static DriverInfo getSelected(Context ctx, String id) {
        if (!DriverPackage.isSafeSingleSegment(id)) return null;
        File dir = new File(driversRoot(ctx), id);
        if (!dir.isDirectory()) return null;
        return readDriverDir(id, dir);
    }

    public static boolean delete(Context ctx, String id) {
        if (!DriverPackage.isSafeSingleSegment(id)) return false;
        File dir = new File(driversRoot(ctx), id);
        if (!dir.exists()) return false;
        unblock(ctx, id);
        return DriverPackage.deleteRecursive(dir);
    }

    private static DriverInfo readDriverDir(String id, File dir) {
        try {
            return new DriverInfo(id, DriverPackage.validateDir(dir, Build.VERSION.SDK_INT), dir);
        } catch (IOException ignored) {
            return null;
        }
    }

    // ------------------------------------------------------------------ importação

    /**
     * Importa um .zip escolhido no seletor de arquivos: extrai numa pasta temporária, valida (meta.json, lib principal,
     * ELF ARM64 com o módulo HAL, API mínima) e só então instala. Lança IOException com a mensagem já traduzida.
     */
    public static DriverInfo importZip(Context ctx, Uri uri) throws IOException {
        try {
            return importZipImpl(ctx, uri);
        } catch (DriverPackage.PackageException e) {
            throw new IOException(describe(e), e);
        }
    }

    private static DriverInfo importZipImpl(Context ctx, Uri uri) throws IOException {
        if (uri == null) throw new IOException(L.t("Arquivo inválido."));
        File root = driversRoot(ctx);
        if (!root.isDirectory() && !root.mkdirs()) {
            throw new IOException(L.t("Não foi possível criar a pasta de drivers."));
        }
        File stage = new File(root, ".importing_" + System.currentTimeMillis());
        if (stage.exists()) DriverPackage.deleteRecursive(stage);
        if (!stage.mkdirs()) throw new IOException(L.t("Não foi possível preparar a extração do driver."));
        try {
            try (InputStream in = ctx.getContentResolver().openInputStream(uri)) {
                if (in == null) throw new IOException(L.t("Não foi possível abrir o arquivo selecionado."));
                DriverPackage.extractZip(in, stage);
            }
            File pkg = DriverPackage.findPackageRoot(stage);
            DriverPackage.Meta meta = DriverPackage.validateDir(pkg, Build.VERSION.SDK_INT);

            String id = DriverPackage.uniqueId(root, meta.name.isEmpty() ? meta.libraryName : meta.name);
            File dest = new File(root, id);
            DriverPackage.moveDir(pkg, dest);
            DriverPackage.makeReadOnly(dest);
            DriverInfo installed = readDriverDir(id, dest);
            if (installed == null) {
                DriverPackage.deleteRecursive(dest);
                throw new IOException(L.t("Falha ao validar o driver após a extração."));
            }
            return installed;
        } finally {
            if (stage.exists()) DriverPackage.deleteRecursive(stage);
        }
    }

    /** Texto do erro de validação no idioma do app. */
    static String describe(DriverPackage.PackageException e) {
        String a = e.arg == null ? "" : e.arg;
        switch (e.err) {
            case ZIP_UNREADABLE: return L.t("Não consegui ler o arquivo .zip.");
            case ZIP_TOO_MANY_ENTRIES: return L.t("O .zip tem arquivos demais para ser um driver.");
            case ZIP_TOO_BIG: return L.t("O .zip é grande demais (limite de 128 MB descompactado).");
            case ZIP_BAD_PATH: return L.t("O .zip tem um caminho inválido (fora da pasta do driver): ") + a;
            case ZIP_IO: return L.t("Erro ao gravar os arquivos do driver (sem espaço?): ") + a;
            case META_MISSING: return L.t("meta.json não encontrado no pacote de driver (.zip).");
            case META_AMBIGUOUS: return L.t("O .zip tem mais de um meta.json: não sei qual é o driver.");
            case META_TOO_BIG: return L.t("meta.json muito grande.");
            case META_INVALID: return L.t("meta.json inválido no pacote de driver.");
            case SCHEMA_UNSUPPORTED: return L.t("Formato de pacote não suportado (schemaVersion ") + a + ").";
            case LIB_NAME_INVALID: return L.t("meta.json sem libraryName .so válido.");
            case MIN_API: return L.t("Este driver exige Android API ") + a + "+.";
            case LIB_MISSING: return L.t("Biblioteca do driver não encontrada no ZIP: ") + a;
            case ELF_NOT_ELF: return L.t("A biblioteca não é um arquivo .so válido: ") + a;
            case ELF_NOT_ARM64: return L.t("A biblioteca não é ARM64 de 64 bits (o app só roda drivers arm64-v8a): ") + a;
            case ELF_NOT_SO: return L.t("A biblioteca não é uma biblioteca compartilhada (.so): ") + a;
            case ELF_NO_HMI:
                return L.t("A biblioteca não é um driver Vulkan de Android (falta o módulo HAL 'HMI'). "
                        + "Pacotes de ICD (Winlator, Linux) não servem: use um pacote do AdrenoTools: ") + a;
            default: return e.getMessage();
        }
    }

    // ------------------------------------------------------------------ resultado do carregamento (jogo -> app)

    /** O que o carregador nativo (vk_loader.c) gravou no arquivo de status na última partida. */
    public static final class LoadStatus {
        public final String state;     // loading | custom | fallback
        public final String reason;    // código (só no fallback)
        public final String driver;
        public final String device;
        public final String api;

        LoadStatus(String state, String reason, String driver, String device, String api) {
            this.state = state;
            this.reason = reason;
            this.driver = driver;
            this.device = device;
            this.api = api;
        }
    }

    public static File statusFile(Context ctx) {
        return new File(ctx.getFilesDir(), STATUS_FILE);
    }

    /** Apaga o status da partida anterior (o jogo grava o novo). */
    public static void clearStatus(Context ctx) {
        //noinspection ResultOfMethodCallIgnored
        statusFile(ctx).delete();
        //noinspection ResultOfMethodCallIgnored
        new File(ctx.getFilesDir(), STATUS_FILE + ".tmp").delete();
    }

    /** null se não há status (o jogo ainda não tentou carregar um driver customizado). */
    public static LoadStatus readStatus(Context ctx) {
        return parseStatus(readSmall(statusFile(ctx)));
    }

    /** Lê o texto "chave=valor" por linha do arquivo de status. null se vazio ou sem "state". */
    static LoadStatus parseStatus(String text) {
        if (text == null || text.isEmpty()) return null;
        String state = "", reason = "", driver = "", device = "", api = "";
        for (String line : text.split("\n")) {
            int eq = line.indexOf('=');
            if (eq <= 0) continue;
            String k = line.substring(0, eq), v = line.substring(eq + 1).trim();
            switch (k) {
                case "state": state = v; break;
                case "reason": reason = v; break;
                case "driver": driver = v; break;
                case "device": device = v; break;
                case "api": api = v; break;
                default: break;
            }
        }
        if (state.isEmpty()) return null;
        return new LoadStatus(state, reason, driver, device, api);
    }

    /** Motivo do fallback, em português (e nos idiomas do app). */
    static String describeReason(String code) {
        switch (code == null ? "" : code) {
            case "env_invalid": return L.t("as configurações do driver estavam incompletas");
            case "hooks_missing": return L.t("faltam os ganchos do AdrenoTools no app");
            case "driver_missing": return L.t("o arquivo do driver não foi encontrado");
            case "open_failed": return L.t("o Android recusou abrir o driver (pode ser incompatível com este aparelho)");
            case "no_gipa": return L.t("o carregador Vulkan não respondeu");
            case "not_mapped": return L.t("o Android usou o driver do sistema no lugar dele");
            case "probe_failed": return L.t("o driver não conseguiu criar uma instância Vulkan");
            case "no_device": return L.t("o driver não achou a GPU");
            case "api_too_old": return L.t("o driver só tem Vulkan 1.0 (o jogo precisa do 1.1)");
            case "no_adrenotools": return L.t("este build do app não inclui o AdrenoTools");
            default: return code == null || code.isEmpty() ? L.t("motivo desconhecido") : code;
        }
    }

    /** Uma linha para a tela de configurações; null se não há o que dizer. */
    public static String describeStatus(LoadStatus s) {
        if (s == null) return null;
        switch (s.state) {
            case "custom": {
                String gpu = s.device.isEmpty() ? "" : " — " + s.device;
                String api = s.api.isEmpty() ? "" : " (Vulkan " + s.api + ")";
                return L.t("Última partida: driver customizado em uso") + gpu + api;
            }
            case "fallback":
                return L.t("Última partida: usou o driver do sistema, porque ") + describeReason(s.reason) + ".";
            case "loading":
                return L.t("Última partida: o jogo fechou enquanto carregava o driver.");
            default:
                return null;
        }
    }

    // ------------------------------------------------------------------ proteção contra driver que derruba o jogo

    private static File pendingFile(Context ctx) {
        return new File(ctx.getFilesDir(), PENDING_FILE);
    }

    private static File blockedFile(Context ctx) {
        return new File(ctx.getFilesDir(), BLOCKED_FILE);
    }

    /**
     * Chamar no começo de cada partida, antes de {@link #beginLaunch}. Se a partida anterior com driver
     * customizado não terminou limpa (a marca de "em andamento" sobrou), o jogo caiu ou foi morto nos
     * primeiros segundos: o driver passa a ficar desligado até o usuário escolhê-lo de novo.
     * Devolve o id desligado agora, ou null.
     */
    public static String blockIfPreviousCrashed(Context ctx) {
        String id = readSmall(pendingFile(ctx));
        if (id == null) return null;
        id = id.trim();
        //noinspection ResultOfMethodCallIgnored
        pendingFile(ctx).delete();
        if (!DriverPackage.isSafeSingleSegment(id)) return null;
        Set<String> blocked = readBlocked(ctx);
        blocked.add(id);
        writeBlocked(ctx, blocked);
        return id;
    }

    /** Marca que uma partida com o driver {@code id} começou. */
    public static void beginLaunch(Context ctx, String id) {
        writeSmall(pendingFile(ctx), id);
    }

    /** A partida terminou limpa ou ficou estável: apaga a marca. */
    public static void endLaunch(Context ctx) {
        //noinspection ResultOfMethodCallIgnored
        pendingFile(ctx).delete();
    }

    public static boolean isBlocked(Context ctx, String id) {
        return readBlocked(ctx).contains(id);
    }

    /** O usuário escolheu o driver de novo (ou o removeu): vale outra tentativa. */
    public static void unblock(Context ctx, String id) {
        Set<String> blocked = readBlocked(ctx);
        if (blocked.remove(id)) writeBlocked(ctx, blocked);
    }

    private static Set<String> readBlocked(Context ctx) {
        Set<String> out = new HashSet<>();
        String text = readSmall(blockedFile(ctx));
        if (text != null) {
            for (String line : text.split("\n")) {
                line = line.trim();
                if (!line.isEmpty()) out.add(line);
            }
        }
        return out;
    }

    private static void writeBlocked(Context ctx, Set<String> ids) {
        if (ids.isEmpty()) {
            //noinspection ResultOfMethodCallIgnored
            blockedFile(ctx).delete();
            return;
        }
        StringBuilder sb = new StringBuilder();
        for (String id : ids) sb.append(id).append('\n');
        writeSmall(blockedFile(ctx), sb.toString());
    }

    private static String readSmall(File f) {
        if (!f.isFile() || f.length() > 16 * 1024) return null;
        try (InputStream in = new FileInputStream(f)) {
            byte[] b = new byte[(int) f.length()];
            int off = 0, n;
            while (off < b.length && (n = in.read(b, off, b.length - off)) > 0) off += n;
            return new String(b, 0, off, StandardCharsets.UTF_8);
        } catch (IOException e) {
            return null;
        }
    }

    private static void writeSmall(File f, String text) {
        try (FileOutputStream out = new FileOutputStream(f)) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
            out.getFD().sync();   // a partida pode morrer logo em seguida: a marca precisa estar no disco
        } catch (IOException ignored) {
        }
    }
}
