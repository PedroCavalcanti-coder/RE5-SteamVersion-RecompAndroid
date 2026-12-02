package com.re5.recompiled;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/**
 * Testes da validação do pacote de driver Vulkan (meta.json, ELF, .zip). Rodam na JVM, sem aparelho:
 * {@code gradlew testDebugUnitTest}. O que só um Adreno prova (carregar o driver) está em
 * docs/INTEGRACAO_DRIVERS_GPU.md.
 */
public class DriverPackageTest {
    private static final int SDK = 35;

    @Rule public TemporaryFolder tmp = new TemporaryFolder();
    private File stage;

    @Before public void setUp() throws IOException {
        stage = tmp.newFolder("stage");
    }

    @After public void tearDown() {
        // Arquivos só de leitura (makeReadOnly) não se apagam no Windows sem isto.
        setWritable(tmp.getRoot());
    }

    private static void setWritable(File f) {
        File[] kids = f.listFiles();
        if (kids != null) for (File k : kids) setWritable(k);
        //noinspection ResultOfMethodCallIgnored
        f.setWritable(true);
    }

    // ------------------------------------------------------------------ meta.json

    private static final String TURNIP_META = "{\"schemaVersion\":1,\"name\":\"Turnip Mesa 24.3\","
            + "\"description\":\"Mesa Turnip para Adreno 6xx/7xx\",\"author\":\"alguem\",\"packageVersion\":\"3\","
            + "\"vendor\":\"Mesa\",\"driverVersion\":\"24.3.0-devel\",\"minApi\":27,\"libraryName\":\"vulkan.ad07xx.so\"}";

    @Test public void metaCompletoDeTurnip() throws Exception {
        DriverPackage.Meta m = DriverPackage.parseMeta(TURNIP_META, SDK);
        assertEquals("Turnip Mesa 24.3", m.name);
        assertEquals("24.3.0-devel", m.driverVersion);
        assertEquals("Mesa", m.vendor);
        assertEquals(27, m.minApi);
        assertEquals("vulkan.ad07xx.so", m.libraryName);
        assertEquals(1, m.schemaVersion);
    }

    @Test public void metaMinimoSoComLibraryName() throws Exception {
        DriverPackage.Meta m = DriverPackage.parseMeta("{\"libraryName\":\"vulkan.adreno.so\"}", SDK);
        assertEquals("vulkan.adreno.so", m.name);   // sem name: usa a lib
        assertEquals(0, m.minApi);
        assertEquals("", m.driverVersion);
    }

    private static DriverPackage.Err metaErr(String json, int sdk) {
        try {
            DriverPackage.parseMeta(json, sdk);
        } catch (DriverPackage.PackageException e) {
            return e.err;
        }
        return null;
    }

    @Test public void metaInvalido() {
        assertEquals(DriverPackage.Err.META_INVALID, metaErr("isto não é json", SDK));
        assertEquals(DriverPackage.Err.META_INVALID, metaErr("", SDK));
        assertEquals(DriverPackage.Err.META_INVALID, metaErr("[1,2]", SDK));
    }

    @Test public void libraryNameInseguroOuAusente() {
        assertEquals(DriverPackage.Err.LIB_NAME_INVALID, metaErr("{}", SDK));
        assertEquals(DriverPackage.Err.LIB_NAME_INVALID, metaErr("{\"libraryName\":\"\"}", SDK));
        assertEquals(DriverPackage.Err.LIB_NAME_INVALID, metaErr("{\"libraryName\":\"vulkan.adreno\"}", SDK));       // não é .so
        assertEquals(DriverPackage.Err.LIB_NAME_INVALID, metaErr("{\"libraryName\":\"../x.so\"}", SDK));            // sobe pasta
        assertEquals(DriverPackage.Err.LIB_NAME_INVALID, metaErr("{\"libraryName\":\"sub/x.so\"}", SDK));
        assertEquals(DriverPackage.Err.LIB_NAME_INVALID, metaErr("{\"libraryName\":\"sub\\\\x.so\"}", SDK));
        assertEquals(DriverPackage.Err.LIB_NAME_INVALID, metaErr("{\"libraryName\":\".hidden.so\"}", SDK));
        assertEquals(DriverPackage.Err.LIB_NAME_INVALID, metaErr("{\"libraryName\":\"a b.so\"}", SDK));
    }

    @Test public void apiMinimaMaiorQueODispositivo() {
        assertEquals(DriverPackage.Err.MIN_API, metaErr("{\"libraryName\":\"v.so\",\"minApi\":36}", 35));
        assertNull(metaErr("{\"libraryName\":\"v.so\",\"minApi\":35}", 35));
        assertNull(metaErr("{\"libraryName\":\"v.so\",\"minApi\":27}", 29));
    }

    @Test public void schemaDesconhecido() {
        assertEquals(DriverPackage.Err.SCHEMA_UNSUPPORTED, metaErr("{\"schemaVersion\":2,\"libraryName\":\"v.so\"}", SDK));
        assertNull(metaErr("{\"schemaVersion\":1,\"libraryName\":\"v.so\"}", SDK));
    }

    @Test public void textosSaemLimposDeControle() throws Exception {
        DriverPackage.Meta m = DriverPackage.parseMeta(
                "{\"libraryName\":\"v.so\",\"name\":\"Bom\\nDriver\\u0000\\u0007x\",\"description\":\"" + "d".repeat(900) + "\"}", SDK);
        assertEquals("Bom Driver  x", m.name);
        assertEquals(400, m.description.length());
    }

    // ------------------------------------------------------------------ ELF sintético

    /** Monta um ELF64 mínimo (cabeçalho, 2 program headers, .dynstr e .dynamic), o suficiente para o leitor. */
    static byte[] elf(int machine, int elfClass, int type, boolean withHmi) {
        String strs = "\0libc.so\0vulkan.adreno.so\0" + (withHmi ? "HMI\0" : "") + "vkGetInstanceProcAddr\0";
        byte[] str = strs.getBytes(StandardCharsets.US_ASCII);
        int needed = 1, soname = 1 + "libc.so\0".length();
        int phOff = 64, strOff = phOff + 2 * 56, dynOff = strOff + ((str.length + 15) & ~15), dynSize = 5 * 16;
        int total = dynOff + dynSize;
        ByteBuffer b = ByteBuffer.allocate(total).order(ByteOrder.LITTLE_ENDIAN);
        b.put(new byte[]{0x7f, 'E', 'L', 'F', (byte) elfClass, 1, 1});
        b.position(16);
        b.putShort((short) type).putShort((short) machine).putInt(1);
        b.putLong(0).putLong(phOff).putLong(0).putInt(0);
        b.putShort((short) 64).putShort((short) 56).putShort((short) 2).putShort((short) 64).putShort((short) 0).putShort((short) 0);
        b.position(phOff);
        // PT_LOAD: o arquivo todo, vaddr == offset
        b.putInt(1).putInt(5).putLong(0).putLong(0).putLong(0).putLong(total).putLong(total).putLong(0x1000);
        // PT_DYNAMIC
        b.putInt(2).putInt(6).putLong(dynOff).putLong(dynOff).putLong(dynOff).putLong(dynSize).putLong(dynSize).putLong(8);
        b.position(strOff);
        b.put(str);
        b.position(dynOff);
        b.putLong(1).putLong(needed);            // DT_NEEDED libc.so
        b.putLong(14).putLong(soname);           // DT_SONAME vulkan.adreno.so
        b.putLong(5).putLong(strOff);            // DT_STRTAB
        b.putLong(10).putLong(str.length);       // DT_STRSZ
        b.putLong(0).putLong(0);                 // DT_NULL
        return b.array();
    }

    private File write(String name, byte[] data) throws IOException {
        File f = new File(tmp.getRoot(), name);
        try (FileOutputStream o = new FileOutputStream(f)) { o.write(data); }
        return f;
    }

    private static DriverPackage.Err elfErr(File f) {
        try {
            DriverPackage.requireDriverElf(f);
        } catch (DriverPackage.PackageException e) {
            return e.err;
        }
        return null;
    }

    @Test public void elfArm64ComHmi() throws Exception {
        DriverPackage.ElfInfo info = DriverPackage.readElf(write("ok.so", elf(183, 2, 3, true)));
        assertTrue(info.hasHmi);
        assertEquals("vulkan.adreno.so", info.soname);
        assertEquals(1, info.needed.size());
        assertEquals("libc.so", info.needed.get(0));
        assertNull(elfErr(write("ok2.so", elf(183, 2, 3, true))));
    }

    @Test public void elfSemHmiNaoEDriverAndroid() throws Exception {
        assertFalse(DriverPackage.readElf(write("a.so", elf(183, 2, 3, false))).hasHmi);
        assertEquals(DriverPackage.Err.ELF_NO_HMI, elfErr(write("b.so", elf(183, 2, 3, false))));
    }

    @Test public void elfDeOutraArquitetura() throws Exception {
        assertEquals(DriverPackage.Err.ELF_NOT_ARM64, elfErr(write("x64.so", elf(62, 2, 3, true))));    // x86-64
        assertEquals(DriverPackage.Err.ELF_NOT_ARM64, elfErr(write("arm32.so", elf(40, 1, 3, true))));  // ARM 32 bits
        assertEquals(DriverPackage.Err.ELF_NOT_SO, elfErr(write("exe", elf(183, 2, 2, true))));         // ET_EXEC
    }

    /** O leitor contra .so reais do clang/NDK (não só contra o ELF sintético acima): os ganchos do APK. */
    @Test public void elfReaisDoApk() throws Exception {
        File dir = new File("src/main/jniLibs/arm64-v8a");
        File hook = new File(dir, "libhook_impl.so");
        org.junit.Assume.assumeTrue(hook.isFile() && hook.length() > 1024);   // LFS não baixado: pula
        DriverPackage.ElfInfo info = DriverPackage.readElf(hook);
        assertEquals("libhook_impl.so", info.soname);
        assertFalse(info.needed.isEmpty());
        assertFalse(info.hasHmi);                                   // gancho não é driver
        assertEquals(DriverPackage.Err.ELF_NO_HMI, elfErr(hook));   // e por isso não passa como driver
        File dxvk = new File(dir, "libdxvk_d3d9.so");
        if (dxvk.isFile() && dxvk.length() > 1024) assertFalse(DriverPackage.readElf(dxvk).needed.isEmpty());
    }

    @Test public void arquivoQueNaoEElf() throws Exception {
        assertEquals(DriverPackage.Err.ELF_NOT_ELF, elfErr(write("t.so", "isto é texto, não um ELF".repeat(10).getBytes(StandardCharsets.UTF_8))));
        assertEquals(DriverPackage.Err.ELF_NOT_ELF, elfErr(write("curto.so", new byte[]{0x7f, 'E', 'L', 'F'})));
        byte[] cortado = elf(183, 2, 3, true);
        byte[] meio = new byte[150];
        System.arraycopy(cortado, 0, meio, 0, meio.length);   // ELF truncado depois dos program headers
        assertNotNull(elfErr(write("cortado.so", meio)));
    }

    // ------------------------------------------------------------------ .zip

    private static byte[] zip(Map<String, byte[]> files) throws IOException {
        ByteArrayOutputStream bo = new ByteArrayOutputStream();
        try (ZipOutputStream z = new ZipOutputStream(bo)) {
            for (Map.Entry<String, byte[]> e : files.entrySet()) {
                z.putNextEntry(new ZipEntry(e.getKey()));
                z.write(e.getValue());
                z.closeEntry();
            }
        }
        return bo.toByteArray();
    }

    private static Map<String, byte[]> pacote(String prefix) {
        Map<String, byte[]> m = new LinkedHashMap<>();
        m.put(prefix + "meta.json", TURNIP_META.getBytes(StandardCharsets.UTF_8));
        m.put(prefix + "vulkan.ad07xx.so", elf(183, 2, 3, true));
        return m;
    }

    private static DriverPackage.Err zipErr(byte[] zip, File stage) {
        try {
            DriverPackage.extractZip(new ByteArrayInputStream(zip), stage);
        } catch (DriverPackage.PackageException e) {
            return e.err;
        } catch (IOException e) {
            return DriverPackage.Err.ZIP_IO;
        }
        return null;
    }

    @Test public void pacoteNaRaizValidaPorInteiro() throws Exception {
        DriverPackage.extractZip(new ByteArrayInputStream(zip(pacote(""))), stage);
        File root = DriverPackage.findPackageRoot(stage);
        assertEquals(stage.getCanonicalFile(), root.getCanonicalFile());
        DriverPackage.Meta m = DriverPackage.validateDir(root, SDK);
        assertEquals("Turnip Mesa 24.3", m.name);
    }

    @Test public void pacoteDentroDeUmaPasta() throws Exception {
        DriverPackage.extractZip(new ByteArrayInputStream(zip(pacote("turnip_v24/"))), stage);
        File root = DriverPackage.findPackageRoot(stage);
        assertEquals("turnip_v24", root.getName());
        DriverPackage.validateDir(root, SDK);
    }

    @Test public void lixoDoMacosEIgnorado() throws Exception {
        Map<String, byte[]> m = pacote("");
        m.put("__MACOSX/._meta.json", new byte[]{1, 2, 3});
        m.put("__MACOSX/meta.json", new byte[]{1, 2, 3});
        DriverPackage.extractZip(new ByteArrayInputStream(zip(m)), stage);
        assertEquals(stage.getCanonicalFile(), DriverPackage.findPackageRoot(stage).getCanonicalFile());
    }

    @Test public void doisMetaJsonSaoAmbiguos() throws Exception {
        Map<String, byte[]> m = pacote("a/");
        m.putAll(pacote("b/"));
        DriverPackage.extractZip(new ByteArrayInputStream(zip(m)), stage);
        try {
            DriverPackage.findPackageRoot(stage);
            fail();
        } catch (DriverPackage.PackageException e) {
            assertEquals(DriverPackage.Err.META_AMBIGUOUS, e.err);
        }
    }

    @Test public void semMetaJson() throws Exception {
        Map<String, byte[]> m = new LinkedHashMap<>();
        m.put("vulkan.so", elf(183, 2, 3, true));
        DriverPackage.extractZip(new ByteArrayInputStream(zip(m)), stage);
        try {
            DriverPackage.findPackageRoot(stage);
            fail();
        } catch (DriverPackage.PackageException e) {
            assertEquals(DriverPackage.Err.META_MISSING, e.err);
        }
    }

    @Test public void zipSlipERecusado() throws Exception {
        Map<String, byte[]> m = pacote("");
        m.put("../fora.so", new byte[]{1});
        assertEquals(DriverPackage.Err.ZIP_BAD_PATH, zipErr(zip(m), stage));
        assertFalse(new File(stage.getParentFile(), "fora.so").exists());

        Map<String, byte[]> w = new LinkedHashMap<>();
        w.put("..\\fora2.so", new byte[]{1});       // barra invertida (zips feitos no Windows)
        assertEquals(DriverPackage.Err.ZIP_BAD_PATH, zipErr(zip(w), tmp.newFolder("s2")));

        Map<String, byte[]> abs = new LinkedHashMap<>();
        abs.put("/etc/passwd", new byte[]{1});      // caminho absoluto fica dentro do stage (não escapa)
        File s3 = tmp.newFolder("s3");
        DriverPackage.extractZip(new ByteArrayInputStream(zip(abs)), s3);
        assertTrue(new File(s3, "etc/passwd").isFile());
    }

    @Test public void zipComEntradasDemais() throws Exception {
        Map<String, byte[]> m = new LinkedHashMap<>();
        for (int i = 0; i <= DriverPackage.MAX_ENTRIES; i++) m.put("f" + i, new byte[]{1});
        assertEquals(DriverPackage.Err.ZIP_TOO_MANY_ENTRIES, zipErr(zip(m), stage));
    }

    @Test public void arquivoQueNaoEZip() throws Exception {
        assertEquals(DriverPackage.Err.ZIP_UNREADABLE, zipErr("não sou um zip".getBytes(StandardCharsets.UTF_8), stage));
        assertEquals(DriverPackage.Err.ZIP_UNREADABLE, zipErr(new byte[0], tmp.newFolder("vazio")));
    }

    @Test public void libAusenteEDriverInvalidoNaoPassam() throws Exception {
        Map<String, byte[]> m = new LinkedHashMap<>();
        m.put("meta.json", TURNIP_META.getBytes(StandardCharsets.UTF_8));   // sem o .so
        DriverPackage.extractZip(new ByteArrayInputStream(zip(m)), stage);
        try {
            DriverPackage.validateDir(stage, SDK);
            fail();
        } catch (DriverPackage.PackageException e) {
            assertEquals(DriverPackage.Err.LIB_MISSING, e.err);
            assertEquals("vulkan.ad07xx.so", e.arg);
        }

        Map<String, byte[]> icd = pacote("");
        icd.put("vulkan.ad07xx.so", elf(183, 2, 3, false));                  // ICD sem o módulo HAL
        File s2 = tmp.newFolder("icd");
        DriverPackage.extractZip(new ByteArrayInputStream(zip(icd)), s2);
        try {
            DriverPackage.validateDir(s2, SDK);
            fail();
        } catch (DriverPackage.PackageException e) {
            assertEquals(DriverPackage.Err.ELF_NO_HMI, e.err);
        }
    }

    // ------------------------------------------------------------------ nomes e arquivos

    @Test public void slugEIdUnico() throws Exception {
        assertEquals("turnip-mesa-24.3", DriverPackage.slug("Turnip Mesa 24.3"));
        assertEquals("driver", DriverPackage.slug("???"));
        assertEquals("driver", DriverPackage.slug(null));
        assertEquals("a-b", DriverPackage.slug("  a / b  "));
        assertEquals("x", DriverPackage.slug("../x"));              // não deixa começar com ponto
        assertTrue(DriverPackage.slug("n".repeat(200)).length() <= 48);

        File root = tmp.newFolder("drivers");
        assertEquals("turnip", DriverPackage.uniqueId(root, "Turnip"));
        assertTrue(new File(root, "turnip").mkdir());
        assertEquals("turnip-2", DriverPackage.uniqueId(root, "Turnip"));
        assertTrue(new File(root, "turnip-2").mkdir());
        assertEquals("turnip-3", DriverPackage.uniqueId(root, "TURNIP"));
    }

    @Test public void idsDePastaPerigososSaoRecusados() {
        assertTrue(DriverPackage.isSafeSingleSegment("turnip-2"));
        assertFalse(DriverPackage.isSafeSingleSegment(""));
        assertFalse(DriverPackage.isSafeSingleSegment(null));
        assertFalse(DriverPackage.isSafeSingleSegment(".."));
        assertFalse(DriverPackage.isSafeSingleSegment(".importing_1"));
        assertFalse(DriverPackage.isSafeSingleSegment("a/b"));
        assertFalse(DriverPackage.isSafeSingleSegment("a\\b"));
    }

    @Test public void somenteLeituraEApagarPastaInteira() throws Exception {
        DriverPackage.extractZip(new ByteArrayInputStream(zip(pacote(""))), stage);
        DriverPackage.makeReadOnly(stage);
        assertFalse(new File(stage, "vulkan.ad07xx.so").canWrite());
        assertTrue(new File(stage, "vulkan.ad07xx.so").canRead());
        setWritable(stage);   // o Windows não apaga arquivo só de leitura; no Android sim
        assertTrue(DriverPackage.deleteRecursive(stage));
        assertFalse(stage.exists());
    }

    @Test public void moverPasta() throws Exception {
        DriverPackage.extractZip(new ByteArrayInputStream(zip(pacote("p/"))), stage);
        File dest = new File(tmp.getRoot(), "instalado");
        DriverPackage.moveDir(new File(stage, "p"), dest);
        assertTrue(new File(dest, "meta.json").isFile());
        assertFalse(new File(stage, "p").exists());
    }

    // ------------------------------------------------------------------ status do carregamento (jogo -> app)

    @Test public void statusDoDriverEmUso() {
        GpuDriverManager.LoadStatus s = GpuDriverManager.parseStatus(
                "state=custom\nreason=\ndriver=/d/gpu_drivers/t/v.so\ndevice=Turnip Adreno (TM) 740\napi=1.3.274\n");
        assertNotNull(s);
        assertEquals("custom", s.state);
        assertEquals("Turnip Adreno (TM) 740", s.device);
        assertEquals("1.3.274", s.api);
        assertTrue(GpuDriverManager.describeStatus(s).contains("Turnip Adreno (TM) 740"));
        assertTrue(GpuDriverManager.describeStatus(s).contains("1.3.274"));
    }

    @Test public void statusDeFalhaTemMotivo() {
        GpuDriverManager.LoadStatus s = GpuDriverManager.parseStatus("state=fallback\nreason=not_mapped\ndriver=x\ndevice=\napi=\n");
        assertEquals("not_mapped", s.reason);
        assertTrue(GpuDriverManager.describeStatus(s).contains(GpuDriverManager.describeReason("not_mapped")));
        assertNotNull(GpuDriverManager.describeStatus(GpuDriverManager.parseStatus("state=loading\n")));
    }

    @Test public void statusInvalidoOuVazio() {
        assertNull(GpuDriverManager.parseStatus(null));
        assertNull(GpuDriverManager.parseStatus(""));
        assertNull(GpuDriverManager.parseStatus("lixo sem igual\n"));
        assertNull(GpuDriverManager.parseStatus("reason=x\n"));                  // sem "state"
        assertEquals("codigo_novo", GpuDriverManager.describeReason("codigo_novo"));   // código desconhecido aparece como veio
    }
}
