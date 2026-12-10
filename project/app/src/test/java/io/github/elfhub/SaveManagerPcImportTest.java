package io.github.elfhub;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = {33})
public class SaveManagerPcImportTest {
    private File tempRoot;

    @Before
    public void setUp() throws Exception {
        tempRoot = Files.createTempDirectory("elfhub_save_import_test").toFile();
    }

    @After
    public void tearDown() {
        deleteRec(tempRoot);
    }

    private static void deleteRec(File f) {
        if (f == null || !f.exists()) return;
        if (f.isDirectory()) {
            File[] kids = f.listFiles();
            if (kids != null) {
                for (File k : kids) deleteRec(k);
            }
        }
        //noinspection ResultOfMethodCallIgnored
        f.delete();
    }

    private static File writeDummy(File parent, String rel, String content) throws Exception {
        File f = new File(parent, rel);
        File p = f.getParentFile();
        if (p != null && !p.exists()) {
            //noinspection ResultOfMethodCallIgnored
            p.mkdirs();
        }
        try (FileOutputStream fos = new FileOutputStream(f)) {
            fos.write(content.getBytes(StandardCharsets.UTF_8));
        }
        return f;
    }

    @Test
    public void unwrapSaveStageDir_findsSaveSubdirWithSiblingReadme() throws Exception {
        File stage = new File(tempRoot, "stage_readme");
        writeDummy(stage, "说明.txt", "PC full CG save");
        writeDummy(stage, "AI6Win.ini", "[Script]\nStartUp=start.mes\n");
        writeDummy(stage, "save/FLAG000", "flag000");
        writeDummy(stage, "save/FLAG001", "flag001");
        writeDummy(stage, "save/SaveData001.dat", "sd001");
        writeDummy(stage, "save/Thm001", "thm001");

        File unwrapped = SaveManagerActivity.unwrapSaveStageDir(stage);
        assertEquals(new File(stage, "save").getCanonicalFile(), unwrapped.getCanonicalFile());
    }

    @Test
    public void unwrapSaveStageDir_findsNestedSaveSubdirInsideWrapperFolder() throws Exception {
        File stage = new File(tempRoot, "stage_nested");
        writeDummy(stage, "人间残渣全CG存档/readme.txt", "put save/ in game dir");
        writeDummy(stage, "人间残渣全CG存档/save/flag000", "flag000");
        writeDummy(stage, "人间残渣全CG存档/save/flag101", "flag101");
        writeDummy(stage, "人间残渣全CG存档/save/savedata101.dat", "sd101");

        File unwrapped = SaveManagerActivity.unwrapSaveStageDir(stage);
        assertEquals(new File(stage, "人间残渣全CG存档/save").getCanonicalFile(), unwrapped.getCanonicalFile());
    }

    @Test
    public void unwrapSaveStageDir_keepsRootWhenRootDirectlyHasSaves() throws Exception {
        File stage = new File(tempRoot, "stage_flat");
        writeDummy(stage, "FLAG000", "flag000");
        writeDummy(stage, "FLAG001", "flag001");
        writeDummy(stage, "SaveData001.dat", "sd001");
        writeDummy(stage, "extra_backup/FLAG002", "flag002");

        File unwrapped = SaveManagerActivity.unwrapSaveStageDir(stage);
        assertEquals(stage.getCanonicalFile(), unwrapped.getCanonicalFile());
    }

    @Test
    public void unwrapSaveStageDir_prefersMatchingGameOverLargerOtherGameInMultiGamePack() throws Exception {
        File stage = new File(tempRoot, "stage_multigame");
        for (int i = 0; i < 10; i++) {
            writeDummy(stage, String.format("媚肉之香/save/FLAG%03d", i), "biniku");
        }
        writeDummy(stage, "民工女友/save/FLAG000", "gatenkei0");
        writeDummy(stage, "民工女友/save/FLAG001", "gatenkei1");

        File unwrapped = SaveManagerActivity.unwrapSaveStageDir(stage, "gatenkei");
        assertEquals(new File(stage, "民工女友/save").getCanonicalFile(), unwrapped.getCanonicalFile());
    }

    @Test
    public void unwrapSaveStageDir_rejectsWrongGameArchive() throws Exception {
        File stage = new File(tempRoot, "stage_wrong_game");
        writeDummy(stage, "媚肉之香/save/FLAG000", "biniku0");
        writeDummy(stage, "媚肉之香/save/FLAG001", "biniku1");

        boolean threw = false;
        try {
            SaveManagerActivity.unwrapSaveStageDir(stage, "gatenkei");
        } catch (java.io.IOException expected) {
            threw = true;
        }
        assertTrue("Expected cross-game archive import into gatenkei to be rejected", threw);
    }

    @Test
    public void canonicalizeAi6SaveFileName_normalizesCaseVariants() {
        assertEquals("FLAG000", SaveManagerActivity.canonicalizeAi6SaveFileName("flag000"));
        assertEquals("FLAG001", SaveManagerActivity.canonicalizeAi6SaveFileName("Flag001"));
        assertEquals("FLAG101", SaveManagerActivity.canonicalizeAi6SaveFileName("flag101"));
        assertEquals("QFLAG", SaveManagerActivity.canonicalizeAi6SaveFileName("qflag"));
        assertEquals("SaveData001.dat", SaveManagerActivity.canonicalizeAi6SaveFileName("savedata001.dat"));
        assertEquals("SaveData101.dat", SaveManagerActivity.canonicalizeAi6SaveFileName("SAVEDATA101.DAT"));
        assertEquals("QSaveData.dat", SaveManagerActivity.canonicalizeAi6SaveFileName("qsavedata.dat"));
        assertEquals("Thm001", SaveManagerActivity.canonicalizeAi6SaveFileName("thm001"));
        assertEquals("QThm", SaveManagerActivity.canonicalizeAi6SaveFileName("qthm"));
        assertEquals("onemes.dat", SaveManagerActivity.canonicalizeAi6SaveFileName("ONEMES.DAT"));
        // AI5WIN 2-digit FLAG08 must NOT be mangled
        assertEquals("FLAG08", SaveManagerActivity.canonicalizeAi6SaveFileName("FLAG08"));
        assertEquals("SaveData001.dat", SaveManagerActivity.normalizeImportRelPath("savedata001.dat", true));
        assertEquals("FLAG000", SaveManagerActivity.normalizeImportRelPath("flag000", true));
    }

    @Test
    public void isLikelyArchiveFile_distinguishesArchivesFromRawPcSaves() {
        byte[] zipHeader = new byte[] { 0x50, 0x4B, 0x03, 0x04, 0, 0, 0, 0 };
        byte[] rarHeader = new byte[] { 0x52, 0x61, 0x72, 0x21, 0x1A, 0x07, 0, 0 };
        byte[] sevenZHeader = new byte[] { 0x37, 0x7A, (byte) 0xBC, (byte) 0xAF, 0x27, 0x1C, 0, 0 };
        byte[] flagHeader = "stage01.mes\0\0\0\0\0".getBytes(StandardCharsets.ISO_8859_1);
        byte[] saveDataHeader = new byte[] { 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };

        assertTrue(SaveManagerActivity.isLikelyArchiveFile("saves.zip", zipHeader, zipHeader.length));
        assertTrue(SaveManagerActivity.isLikelyArchiveFile("saves.rar", rarHeader, rarHeader.length));
        assertTrue(SaveManagerActivity.isLikelyArchiveFile("saves.7z", sevenZHeader, sevenZHeader.length));
        assertTrue(SaveManagerActivity.isLikelyArchiveFile("no_ext_zip", zipHeader, zipHeader.length));

        assertFalse(SaveManagerActivity.isLikelyArchiveFile("FLAG000", flagHeader, flagHeader.length));
        assertFalse(SaveManagerActivity.isLikelyArchiveFile("FLAG001", flagHeader, flagHeader.length));
        assertFalse(SaveManagerActivity.isLikelyArchiveFile("SaveData001.dat", saveDataHeader, saveDataHeader.length));
        assertFalse(SaveManagerActivity.isLikelyArchiveFile("Thm001", saveDataHeader, saveDataHeader.length));
        assertFalse(SaveManagerActivity.isLikelyArchiveFile("onemes.dat", saveDataHeader, saveDataHeader.length));
    }

    @Test
    public void isRecognizedSaveFileName_filtersReadmeAndRecognizesPcSaves() {
        assertTrue(SaveManagerActivity.isRecognizedSaveFileName("FLAG000"));
        assertTrue(SaveManagerActivity.isRecognizedSaveFileName("flag001"));
        assertTrue(SaveManagerActivity.isRecognizedSaveFileName("FLAG101"));
        assertTrue(SaveManagerActivity.isRecognizedSaveFileName("SaveData001.dat"));
        assertTrue(SaveManagerActivity.isRecognizedSaveFileName("savedata101.dat"));
        assertTrue(SaveManagerActivity.isRecognizedSaveFileName("thm001"));
        assertTrue(SaveManagerActivity.isRecognizedSaveFileName("onemes.dat"));
        assertTrue(SaveManagerActivity.isRecognizedSaveFileName("save01.dat"));

        assertFalse(SaveManagerActivity.isRecognizedSaveFileName("说明.txt"));
        assertFalse(SaveManagerActivity.isRecognizedSaveFileName("readme.md"));
        assertFalse(SaveManagerActivity.isRecognizedSaveFileName("AI6Win.ini"));
        assertFalse(SaveManagerActivity.isRecognizedSaveFileName("AI6WIN.exe"));
        assertFalse(SaveManagerActivity.isRecognizedSaveFileName("cover.jpg"));
    }
}
