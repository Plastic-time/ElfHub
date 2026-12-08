package io.github.elfhub

import android.app.AlertDialog
import android.app.Dialog
import android.content.ActivityNotFoundException
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.os.StatFs
import android.provider.DocumentsContract
import android.view.LayoutInflater
import android.view.MenuItem
import android.view.View
import android.view.ViewGroup
import android.widget.BaseAdapter
import android.widget.Button
import android.widget.ListView
import android.widget.TextView
import android.widget.Toast
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.io.RandomAccessFile
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.Executors
import java.util.concurrent.RejectedExecutionException
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream

/**
 * Save Manager supporting ZIP backup/restore and inspection of AI6WIN `FLAG000..FLAG100`,
 * `Thm001..Thm100`, `onemes.dat`, and AI5WIN save files.
 */
class SaveManagerActivity : ThemedActivity(), GameAccentHost {
    companion object {
        private const val REQ_EXPORT_ZIP = 3001
        private const val REQ_IMPORT_ZIP = 3002
        private const val SAVE_SPACE_MARGIN_BYTES = 16L * 1024L * 1024L
        private val FLAG_SLOT_REGEX = Regex("^flag(\\d{2,3})(?:\\.dat)?$", RegexOption.IGNORE_CASE)
        private val QFLAG_REGEX = Regex("^qflag(?:\\.dat)?$", RegexOption.IGNORE_CASE)
        private val THUMB_SLOT_REGEX = Regex("^thm(\\d{2,3})(?:\\.(?:bmp|png|dat))?$", RegexOption.IGNORE_CASE)
        private val QTHM_REGEX = Regex("^qthm(?:\\.(?:bmp|png|dat))?$", RegexOption.IGNORE_CASE)
        private val DAT_SLOT_REGEX = Regex("^(?:save|data|slot)?(\\d{1,3})\\.dat$", RegexOption.IGNORE_CASE)

        // Application-scoped single-thread executor and global lock for ALL save reads/writes so
        // Activity recreation never races with an in-progress clear/export/import/delete transaction.
        private val saveTxExecutor = Executors.newSingleThreadExecutor { r ->
            Thread(r, "SaveManagerTx").apply { isDaemon = true }
        }
        private val globalTxInProgress = AtomicBoolean(false)
    }

    private data class SaveFileItem(
        val file: File,
        val relativePath: String,
        val sizeBytes: Long,
        val lastModifiedMs: Long,
        val isLog: Boolean,
        val tagLabel: String,
        val tagTone: UiKit.Tone,
        val sortPriority: Int,
        val scenarioName: String? = null
    )

    private lateinit var gameId: String
    private lateinit var entry: ElfCatalogEntry
    private lateinit var saveDir: File
    private lateinit var listView: ListView
    private lateinit var emptyView: TextView
    private lateinit var targetTitle: TextView
    private lateinit var targetSummary: TextView
    private var files: List<SaveFileItem> = emptyList()
    private lateinit var adapter: SaveFileAdapter
    private val dateFmt = SimpleDateFormat("yyyy-MM-dd HH:mm", Locale.getDefault())
    private val refreshGeneration = AtomicInteger(0)
    private var activeProgressDialog: Dialog? = null

    override fun activeGameAccentColor(): Int =
        if (::entry.isInitialized) entry.accentColor else UiKit.primaryColor(this)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_save_manager)
        actionBar?.setDisplayHomeAsUpEnabled(true)

        gameId = intent.getStringExtra(GameHubActivity.EXTRA_GAME_ID)
            ?: GameCatalog.entries.firstOrNull()?.id.orEmpty()
        entry = ElfRuntimeUtils.entryFor(this, gameId)
        saveDir = AppStorage.gameSaveDirPath(this, gameId)
        title = "${entry.localizedTitle(this)} · ${getString(R.string.action_save_manager)}"

        listView = findViewById(R.id.save_file_list)
        val header = LayoutInflater.from(this).inflate(R.layout.save_manager_header, listView, false)
        listView.addHeaderView(header, null, false)

        val accent = entry.accentColor
        header.findViewById<View>(R.id.save_header_card)?.background =
            UiKit.accentCard(this, accent, R.dimen.ui_radius_card, clickable = false)

        targetTitle = header.findViewById(R.id.save_target_title)
        targetSummary = header.findViewById(R.id.save_target_summary)
        emptyView = header.findViewById(R.id.save_empty_view)

        val btnImport = header.findViewById<Button>(R.id.btn_import_saves)
        val btnExport = header.findViewById<Button>(R.id.btn_export_saves)
        val btnPath = header.findViewById<Button>(R.id.btn_switch_game)
        val btnClear = header.findViewById<Button>(R.id.btn_clear_saves)

        UiKit.styleTonalAccentButton(btnImport, accent)
        UiKit.styleTonalAccentButton(btnExport, accent)
        UiKit.styleTonalAccentButton(btnPath, accent)
        UiKit.styleWhiteDangerButton(btnClear)

        btnImport.setOnClickListener {
            if (AppStorage.isMigrationInProgress()) {
                AppStorage.notifyMigrationInProgress(this)
                return@setOnClickListener
            }
            if (globalTxInProgress.get() || blockIfGameRunning()) return@setOnClickListener
            val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                addCategory(Intent.CATEGORY_OPENABLE)
                type = "*/*"
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            try {
                @Suppress("DEPRECATION")
                startActivityForResult(intent, REQ_IMPORT_ZIP)
            } catch (_: ActivityNotFoundException) {
                Toast.makeText(this, R.string.picker_unavailable, Toast.LENGTH_SHORT).show()
            }
        }
        btnExport.setOnClickListener {
            if (AppStorage.isMigrationInProgress()) {
                AppStorage.notifyMigrationInProgress(this)
                return@setOnClickListener
            }
            if (globalTxInProgress.get()) return@setOnClickListener
            val exportable = files.filterNot { it.isLog }
            if (exportable.isEmpty()) {
                Toast.makeText(this, R.string.save_manager_empty, Toast.LENGTH_SHORT).show()
                return@setOnClickListener
            }
            val intent = Intent(Intent.ACTION_CREATE_DOCUMENT).apply {
                addCategory(Intent.CATEGORY_OPENABLE)
                type = "application/zip"
                putExtra(Intent.EXTRA_TITLE, "${gameId}_saves.zip")
            }
            try {
                @Suppress("DEPRECATION")
                startActivityForResult(intent, REQ_EXPORT_ZIP)
            } catch (_: ActivityNotFoundException) {
                Toast.makeText(this, R.string.picker_unavailable, Toast.LENGTH_SHORT).show()
            }
        }
        btnPath.setOnClickListener {
            val path = saveDir.absolutePath
            AlertDialog.Builder(this)
                .setTitle(R.string.save_manager_switch_dir)
                .setMessage(path)
                .setPositiveButton(R.string.ok, null)
                .setNeutralButton(GamepadBridge.tr(this, "复制路径", "パスをコピー", "Copy Path")) { _, _ ->
                    val cm = getSystemService(CLIPBOARD_SERVICE) as? ClipboardManager
                    cm?.setPrimaryClip(ClipData.newPlainText("Save Directory", path))
                    Toast.makeText(
                        this,
                        GamepadBridge.tr(this, "已复制路径", "パスをコピーしました", "Path copied"),
                        Toast.LENGTH_SHORT
                    ).show()
                }
                .show()
                .also { UiKit.tintAlertDialog(it, accent) }
        }
        btnClear.setOnClickListener {
            if (AppStorage.isMigrationInProgress()) {
                AppStorage.notifyMigrationInProgress(this)
                return@setOnClickListener
            }
            if (globalTxInProgress.get() || blockIfGameRunning()) return@setOnClickListener
            if (files.isEmpty()) {
                Toast.makeText(this, R.string.save_manager_empty, Toast.LENGTH_SHORT).show()
                return@setOnClickListener
            }
            AlertDialog.Builder(this)
                .setTitle(R.string.save_manager_clear)
                .setMessage(getString(R.string.save_clear_confirm_msg, files.size))
                .setPositiveButton(R.string.confirm) { _, _ ->
                    if (AppStorage.isMigrationInProgress()) {
                        AppStorage.notifyMigrationInProgress(this)
                        return@setPositiveButton
                    }
                    if (blockIfGameRunning() || !globalTxInProgress.compareAndSet(false, true)) return@setPositiveButton
                    val dlg = InstallManager.showIndefiniteDialog(
                        this,
                        getString(R.string.save_manager_clear),
                        GamepadBridge.tr(this, "正在清理存档…", "セーブデータを削除中…", "Clearing saves..."),
                        entry.accentColor
                    )
                    activeProgressDialog = dlg
                    val targetDir = saveDir
                    try {
                        saveTxExecutor.execute {
                            try {
                                targetDir.listFiles()?.forEach { child ->
                                    if (!(child.isDirectory && child.name.equals("screenshots", ignoreCase = true))) {
                                        child.deleteRecursively()
                                    }
                                }
                                runOnUiThread {
                                    safeDismissProgress(dlg)
                                    if (!isFinishing && !isDestroyed) {
                                        refresh()
                                        Toast.makeText(this, R.string.save_cleared_toast, Toast.LENGTH_SHORT).show()
                                    }
                                }
                            } catch (_: Exception) {
                                runOnUiThread {
                                    safeDismissProgress(dlg)
                                    if (!isFinishing && !isDestroyed) refresh()
                                }
                            } finally {
                                globalTxInProgress.set(false)
                            }
                        }
                    } catch (_: RejectedExecutionException) {
                        globalTxInProgress.set(false)
                        safeDismissProgress(dlg)
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
                .also { UiKit.tintAlertDialog(it, accent) }
        }

        adapter = SaveFileAdapter()
        listView.adapter = adapter
        listView.setOnItemClickListener { _, _, pos, _ ->
            val idx = pos - listView.headerViewsCount
            val f = files.getOrNull(idx) ?: return@setOnItemClickListener
            showSaveFileMenu(f)
        }
        refresh()
    }

    override fun onDestroy() {
        refreshGeneration.incrementAndGet()
        try { if (activeProgressDialog?.isShowing == true) activeProgressDialog?.dismiss() } catch (_: Throwable) {}
        activeProgressDialog = null
        super.onDestroy()
    }

    private fun safeDismissProgress(dlg: Dialog) {
        if (activeProgressDialog === dlg) activeProgressDialog = null
        try { if (dlg.isShowing) dlg.dismiss() } catch (_: Throwable) {}
    }

    private fun isThisGameRunning(): Boolean =
        ElfRuntimeUtils.isGameProcessRunning(this) && AppSettings.getRunningGameId(this) == gameId

    private fun blockIfGameRunning(): Boolean {
        if (!isThisGameRunning()) return false
        val name = entry.localizedTitle(this)
        AlertDialog.Builder(this)
            .setTitle(R.string.action_save_manager)
            .setMessage(
                GamepadBridge.tr(
                    this,
                    "《$name》正在后台运行，请先退出游戏后再导入或修改存档。",
                    "「$name」が実行中です。セーブデータのインポートや変更前にゲームを終了してください。",
                    "\"$name\" is currently running. Please exit the game before importing or modifying saves."
                )
            )
            .setPositiveButton(R.string.ok, null)
            .show()
            .also { UiKit.tintAlertDialog(it, entry.accentColor) }
        return true
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean {
        if (item.itemId == android.R.id.home) {
            finish()
            return true
        }
        return super.onOptionsItemSelected(item)
    }

    private fun resolveIsAi6Game(appCtx: android.content.Context, collectedFiles: List<File>): Boolean {
        val override = ElfEngine.fromId(AppSettings.getGameEngineOverride(appCtx, gameId))
        if (override != null) return override == ElfEngine.AI6WIN

        val lctx = AppSettings.wrapThemeContext(appCtx)
        val installed = runCatching { GameList.findInstalledById(lctx, gameId) }.getOrNull()
        if (installed != null && installed.gameRoot != null) {
            return installed.effectiveEngine(lctx) == ElfEngine.AI6WIN
        }
        GameCatalog.findById(gameId)?.let { return it.engine == ElfEngine.AI6WIN }

        // Unrecognized custom game whose game directory is unavailable: infer AI6WIN vs AI5WIN
        // from actual save files rather than blindly defaulting AI5WIN `FLAG08` saves to AI6WIN.
        var sawTwoDigitFlag = false
        for (f in collectedFiles) {
            val name = f.name
            if (QFLAG_REGEX.matches(name) ||
                QTHM_REGEX.matches(name) ||
                THUMB_SLOT_REGEX.matches(name) ||
                name.equals("onemes.dat", ignoreCase = true)
            ) {
                return true
            }
            val m = FLAG_SLOT_REGEX.matchEntire(name)
            if (m != null) {
                val digits = m.groupValues[1]
                if (digits.length == 3 && !name.contains('.')) return true
                if (inspectAi6SaveSlot(f) != null) return true
                if (digits.length == 2) sawTwoDigitFlag = true
            }
        }
        return !sawTwoDigitFlag && entry.engine == ElfEngine.AI6WIN
    }

    private fun isSaveSlotFile(fileName: String): Boolean =
        FLAG_SLOT_REGEX.matches(fileName) || QFLAG_REGEX.matches(fileName) || DAT_SLOT_REGEX.matches(fileName)

    private fun readLe32Unsigned(raf: RandomAccessFile, buf: ByteArray): Long? {
        if (raf.read(buf, 0, 4) != 4) return null
        return (buf[0].toLong() and 0xFFL) or
            ((buf[1].toLong() and 0xFFL) shl 8) or
            ((buf[2].toLong() and 0xFFL) shl 16) or
            ((buf[3].toLong() and 0xFFL) shl 24)
    }

    /**
     * Mirrors native `ai6_save_peek_slot()`: inspects the first 260 bytes of an AI6WIN save slot
     * (`FLAG001..100` / `QFLAG`), rejects `.lib`/`flagini.mes` and boot placeholders
     * (`main.mes`/`start.mes` with `g0[48] == 0xFFFFFFFF`), and returns the saved scenario name.
     */
    private fun inspectAi6SaveSlot(file: File): String? {
        val fileLen = file.length()
        if (!file.isFile || fileLen < 264L) return null
        return try {
            RandomAccessFile(file, "r").use { raf ->
                val header = ByteArray(260)
                raf.readFully(header)
                var nul = 0
                while (nul < 260 && header[nul] != 0.toByte()) nul++
                if (nul == 0) return null
                val rawName = String(header, 0, nul, Charsets.ISO_8859_1).trim()
                if (rawName.isEmpty()) return null
                if (rawName.any { it.code < 0x20 || it.code == 0x7F }) return null
                val lower = rawName.lowercase(Locale.ROOT)
                if (lower == "flagini.mes" ||
                    lower == "liblary.lib" ||
                    lower == "library.lib" ||
                    lower.endsWith(".lib")
                ) {
                    return null
                }
                if (lower == "main.mes" || lower == "start.mes") {
                    val tmp4 = ByteArray(4)
                    var ckpt = 0xFFFFFFFFL
                    val g0Cnt = readLe32Unsigned(raf, tmp4) ?: 0L
                    if (g0Cnt in 49L..4096L) {
                        for (i in 0..48) {
                            val type = readLe32Unsigned(raf, tmp4) ?: break
                            val num = readLe32Unsigned(raf, tmp4) ?: break
                            val sl = readLe32Unsigned(raf, tmp4) ?: break
                            if (sl > 65536L) break
                            if (sl > 0L) {
                                val nextPos = raf.filePointer + sl
                                if (nextPos > fileLen) break
                                raf.seek(nextPos)
                            }
                            if (i == 48 && type == 0L) {
                                ckpt = num
                            }
                        }
                    }
                    if (ckpt == 0xFFFFFFFFL) return null
                }
                rawName
            }
        } catch (_: Throwable) {
            null
        }
    }

    private data class SaveClassification(
        val tagLabel: String,
        val tagTone: UiKit.Tone,
        val sortPriority: Int,
        val scenarioName: String? = null
    )

    private fun classifySaveFile(file: File, ai6Context: Boolean): SaveClassification {
        if (ErrorReportKit.isLogFile(file)) {
            return SaveClassification(getString(R.string.save_tag_log), UiKit.Tone.WARNING, sortPriority = 1)
        }
        val name = file.name
        if (QFLAG_REGEX.matches(name)) {
            val scenario = inspectAi6SaveSlot(file)
            return if (scenario != null) {
                SaveClassification("QUICKSAVE", UiKit.Tone.PRIMARY, sortPriority = 2, scenarioName = scenario)
            } else {
                SaveClassification("EMPTY", UiKit.Tone.NEUTRAL, sortPriority = 0)
            }
        }
        if (QTHM_REGEX.matches(name)) {
            return SaveClassification("QTHUMB", UiKit.Tone.NEUTRAL, sortPriority = 1)
        }
        val flagMatch = FLAG_SLOT_REGEX.matchEntire(name)
        if (flagMatch != null) {
            val digits = flagMatch.groupValues[1]
            val slot = digits.toIntOrNull() ?: 0
            if (slot == 0) {
                return SaveClassification("GLOBAL", UiKit.Tone.INFO, sortPriority = 1)
            }
            val label = if (digits.length == 2) {
                String.format(Locale.US, "SLOT #%02d", slot)
            } else {
                String.format(Locale.US, "SLOT #%03d", slot)
            }
            if (ai6Context || (digits.length == 3 && !name.contains('.'))) {
                val scenario = inspectAi6SaveSlot(file)
                return if (scenario != null) {
                    SaveClassification(label, UiKit.Tone.PRIMARY, sortPriority = 2, scenarioName = scenario)
                } else {
                    SaveClassification("EMPTY", UiKit.Tone.NEUTRAL, sortPriority = 0)
                }
            }
            return SaveClassification(label, UiKit.Tone.PRIMARY, sortPriority = 2)
        }
        val thumbMatch = THUMB_SLOT_REGEX.matchEntire(name)
        if (thumbMatch != null) {
            return SaveClassification("THUMB #${thumbMatch.groupValues[1]}", UiKit.Tone.NEUTRAL, sortPriority = 1)
        }
        if (name.equals("onemes.dat", ignoreCase = true)) {
            return SaveClassification("READ", UiKit.Tone.INFO, sortPriority = 1)
        }
        val datSlotMatch = DAT_SLOT_REGEX.matchEntire(name)
        if (datSlotMatch != null) {
            val digits = datSlotMatch.groupValues[1]
            val slot = digits.toIntOrNull() ?: 0
            return if (slot == 0) {
                SaveClassification("GLOBAL", UiKit.Tone.INFO, sortPriority = 1)
            } else {
                SaveClassification(String.format(Locale.US, "SLOT #%02d", slot), UiKit.Tone.PRIMARY, sortPriority = 2)
            }
        }
        val ext = file.extension.uppercase(Locale.ROOT)
        val fallbackLabel = if (ext.isNotEmpty()) ext else "SAVE"
        return SaveClassification(fallbackLabel, UiKit.Tone.PRIMARY, sortPriority = 1)
    }

    private fun refresh() {
        targetTitle.text = entry.localizedTitle(this)
        val gen = refreshGeneration.incrementAndGet()
        val dir = saveDir
        val appCtx = applicationContext
        try {
            saveTxExecutor.execute {
                val items = runCatching {
                    val rawFiles = collectFiles(dir)
                    val ai6Context = resolveIsAi6Game(appCtx, rawFiles)
                    rawFiles.map { f ->
                        val rel = f.relativeTo(dir).path
                        val info = classifySaveFile(f, ai6Context)
                        SaveFileItem(
                            file = f,
                            relativePath = rel,
                            sizeBytes = f.length(),
                            lastModifiedMs = f.lastModified(),
                            isLog = ErrorReportKit.isLogFile(f),
                            tagLabel = info.tagLabel,
                            tagTone = info.tagTone,
                            sortPriority = info.sortPriority,
                            scenarioName = info.scenarioName
                        )
                    }.sortedWith(
                        compareByDescending<SaveFileItem> { it.sortPriority }
                            .thenByDescending { it.lastModifiedMs }
                            .thenBy { it.relativePath }
                    )
                }.getOrDefault(emptyList())
                val totalBytes = items.sumOf { it.sizeBytes }
                runOnUiThread {
                    if (isFinishing || isDestroyed || refreshGeneration.get() != gen) return@runOnUiThread
                    files = items
                    targetSummary.text = getString(
                        R.string.save_manager_dir_summary,
                        items.size,
                        ElfRuntimeUtils.formatSize(totalBytes)
                    )
                    if (items.isEmpty()) {
                        UiKit.bindEmptyState(emptyView, R.drawable.ic_save, getString(R.string.save_manager_empty))
                        emptyView.visibility = View.VISIBLE
                    } else {
                        emptyView.visibility = View.GONE
                    }
                    adapter.notifyDataSetChanged()
                }
            }
        } catch (_: RejectedExecutionException) {
        }
    }

    private fun deleteSingleFile(file: File) {
        if (AppStorage.isMigrationInProgress()) {
            AppStorage.notifyMigrationInProgress(this)
            return
        }
        if (!globalTxInProgress.compareAndSet(false, true)) return
        try {
            saveTxExecutor.execute {
                try {
                    runCatching { file.delete() }
                } finally {
                    globalTxInProgress.set(false)
                }
                runOnUiThread {
                    if (!isFinishing && !isDestroyed) refresh()
                }
            }
        } catch (_: RejectedExecutionException) {
            globalTxInProgress.set(false)
        }
    }

    private fun exportLogFileAsync(file: File) {
        val appCtx = applicationContext
        try {
            saveTxExecutor.execute {
                val report = runCatching { ErrorReportKit.buildFromLogFile(appCtx, file) }.getOrNull() ?: return@execute
                runOnUiThread {
                    if (!isFinishing && !isDestroyed) {
                        ErrorReportKit.startExport(this, report.exportText, file.name)
                    }
                }
            }
        } catch (_: RejectedExecutionException) {
        }
    }

    private fun showSaveFileMenu(item: SaveFileItem) {
        val f = item.file
        val rel = item.relativePath
        if (item.isLog) {
            val options = arrayOf(
                getString(R.string.error_report_view),
                getString(R.string.error_report_share),
                getString(R.string.error_report_btn_export),
                getString(R.string.save_delete)
            )
            AlertDialog.Builder(this)
                .setTitle("$rel · ${ElfRuntimeUtils.formatSize(item.sizeBytes)}")
                .setItems(options) { _, which ->
                    when (which) {
                        0 -> ErrorReportKit.showFromFile(this, f)
                        1 -> ErrorReportKit.shareFromFile(this, f)
                        2 -> exportLogFileAsync(f)
                        3 -> deleteSingleFile(f)
                    }
                }
                .setNegativeButton(R.string.cancel, null)
                .show()
                .also { UiKit.tintAlertDialog(it, entry.accentColor) }
            return
        }
        val msgBase = "${ElfRuntimeUtils.formatSize(item.sizeBytes)} · ${dateFmt.format(Date(item.lastModifiedMs))}"
        val msg = if (!item.scenarioName.isNullOrBlank()) "${item.scenarioName}\n$msgBase" else msgBase
        AlertDialog.Builder(this)
            .setTitle("$rel (${item.tagLabel})")
            .setMessage(msg)
            .setPositiveButton(R.string.ok, null)
            .setNegativeButton(R.string.save_delete) { _, _ ->
                if (blockIfGameRunning()) return@setNegativeButton
                deleteSingleFile(f)
            }
            .show()
            .also { UiKit.tintAlertDialog(it, entry.accentColor) }
    }

    private fun collectFiles(dir: File): List<File> {
        if (!dir.isDirectory) return emptyList()
        val out = mutableListOf<File>()
        dir.walkTopDown()
            .onEnter { d ->
                d == dir || (!d.name.startsWith(".") && !d.name.equals("screenshots", ignoreCase = true))
            }
            .forEach { if (it.isFile && !it.name.startsWith(".")) out += it }
        return out.sortedByDescending { it.lastModified() }
    }

    private fun unwrapSaveStageDir(stageDir: File): File {
        var cur = stageDir
        for (depth in 0 until 4) {
            val entries = cur.listFiles()?.filterNot { f ->
                val low = f.name.lowercase(Locale.ROOT)
                low.startsWith(".") || low == "__macosx" || low == "thumbs.db" || low == "desktop.ini"
            } ?: break
            if (entries.size == 1 && entries[0].isDirectory) {
                cur = entries[0]
            } else {
                break
            }
        }
        return cur
    }

    @Deprecated("Deprecated in Java")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        @Suppress("DEPRECATION")
        super.onActivityResult(requestCode, resultCode, data)
        val uri = data?.data ?: return
        if (resultCode != RESULT_OK) return
        when (requestCode) {
            REQ_EXPORT_ZIP -> exportZip(uri)
            REQ_IMPORT_ZIP -> importZip(uri)
        }
    }

    private fun exportZip(uri: Uri) {
        if (AppStorage.isMigrationInProgress()) {
            AppStorage.notifyMigrationInProgress(this)
            return
        }
        if (!globalTxInProgress.compareAndSet(false, true)) return
        val dlg = InstallManager.showIndefiniteDialog(
            this,
            getString(R.string.save_manager_export),
            GamepadBridge.tr(this, "正在导出存档…", "セーブデータをエクスポート中…", "Exporting saves..."),
            entry.accentColor
        )
        activeProgressDialog = dlg
        val appCtx = applicationContext
        val dir = saveDir
        try {
            saveTxExecutor.execute {
                try {
                    val base = dir.canonicalFile
                    val snapshot = collectFiles(dir).filterNot { ErrorReportKit.isLogFile(it) }
                    if (snapshot.isEmpty()) {
                        runCatching { DocumentsContract.deleteDocument(appCtx.contentResolver, uri) }
                        runOnUiThread {
                            safeDismissProgress(dlg)
                            if (!isFinishing && !isDestroyed) {
                                Toast.makeText(this, R.string.save_manager_empty, Toast.LENGTH_SHORT).show()
                            }
                        }
                        return@execute
                    }
                    val os = appCtx.contentResolver.openOutputStream(uri)
                        ?: throw IOException("Cannot open export destination")
                    os.use { rawOut ->
                        ZipOutputStream(BufferedOutputStream(rawOut, 256 * 1024)).use { zos ->
                            snapshot.forEach { f ->
                                val rel = f.canonicalFile.relativeTo(base).path.replace('\\', '/')
                                zos.putNextEntry(ZipEntry(rel))
                                FileInputStream(f).use { it.copyTo(zos, bufferSize = 256 * 1024) }
                                zos.closeEntry()
                            }
                        }
                    }
                    runOnUiThread {
                        safeDismissProgress(dlg)
                        if (!isFinishing && !isDestroyed) {
                            Toast.makeText(this, getString(R.string.save_export_done_toast, snapshot.size), Toast.LENGTH_SHORT).show()
                        }
                    }
                } catch (e: Exception) {
                    runCatching { DocumentsContract.deleteDocument(appCtx.contentResolver, uri) }
                    runOnUiThread {
                        safeDismissProgress(dlg)
                        if (!isFinishing && !isDestroyed) {
                            val detail = e.message?.takeIf { it.isNotBlank() }
                            val msg = if (detail != null) {
                                "${getString(R.string.save_export_failed_toast)}: $detail"
                            } else {
                                getString(R.string.save_export_failed_toast)
                            }
                            Toast.makeText(this, msg, Toast.LENGTH_LONG).show()
                        }
                    }
                } finally {
                    globalTxInProgress.set(false)
                }
            }
        } catch (_: RejectedExecutionException) {
            globalTxInProgress.set(false)
            safeDismissProgress(dlg)
        }
    }

    private fun importZip(uri: Uri) {
        if (AppStorage.isMigrationInProgress()) {
            AppStorage.notifyMigrationInProgress(this)
            return
        }
        if (blockIfGameRunning() || !globalTxInProgress.compareAndSet(false, true)) return
        val dlg = InstallManager.showIndefiniteDialog(
            this,
            getString(R.string.save_manager_import),
            GamepadBridge.tr(this, "正在验证并导入存档…", "セーブデータを検証・インポート中…", "Verifying and importing saves..."),
            entry.accentColor
        )
        activeProgressDialog = dlg
        val appCtx = applicationContext
        val dir = saveDir
        val encryptedHint = getString(R.string.import_encrypted_hint)
        val noSpaceMsg = getString(R.string.import_no_space)
        try {
            saveTxExecutor.execute {
                dir.parentFile?.let { savesRoot ->
                    savesRoot.mkdirs()
                    AppStorage.ensureNoMedia(savesRoot)
                }
                dir.mkdirs()
                val workParent = dir.parentFile?.takeIf { it.isDirectory || it.mkdirs() } ?: AppStorage.cacheDir(appCtx)
                val stamp = System.currentTimeMillis()
                val stageDir = File(workParent, ".import_stage_${dir.name}_$stamp")
                val rollbackDir = File(workParent, ".import_rollback_${dir.name}_$stamp")
                var rollbackAttempted = false
                var rollbackComplete = true
                try {
                    stageDir.mkdirs()
                    var stagedCount = 0
                    val extractedByLibarchive = try {
                        val res = ArchiveExtractor.extractUriToDirectory(
                            context = appCtx,
                            uri = uri,
                            destDir = stageDir
                        )
                        if (res.passwordProtected) {
                            throw IOException(encryptedHint)
                        }
                        stagedCount = res.filesExtracted
                        true
                    } catch (_: UnsatisfiedLinkError) {
                        false
                    }

                    if (!extractedByLibarchive) {
                        val buf = ByteArray(256 * 1024)
                        val charsets = listOf(
                            Charsets.UTF_8,
                            runCatching { java.nio.charset.Charset.forName("Shift_JIS") }.getOrNull(),
                            runCatching { java.nio.charset.Charset.forName("GBK") }.getOrNull()
                        ).filterNotNull()
                        var lastZipErr: Exception? = null
                        var decodedOk = false
                        for (cs in charsets) {
                            runCatching { stageDir.listFiles()?.forEach { it.deleteRecursively() } }
                            val stageResolver = ArchiveExtractor.CaseInsensitivePathResolver(stageDir)
                            stagedCount = 0
                            var stagedBytes = 0L
                            var lastSpaceCheck = 0L
                            try {
                                val ins = appCtx.contentResolver.openInputStream(uri)
                                    ?: throw IOException("Cannot open selected archive")
                                ins.use { rawIn ->
                                    ZipInputStream(BufferedInputStream(rawIn, 256 * 1024), cs).use { zis ->
                                        while (true) {
                                            val ze = zis.nextEntry ?: break
                                            if (ze.isDirectory) {
                                                zis.closeEntry()
                                                continue
                                            }
                                            val rel = ArchiveExtractor.sanitizeRelPath(ze.name)
                                            if (rel == null ||
                                                rel.startsWith("__MACOSX/", ignoreCase = true) ||
                                                rel.substringAfterLast('/').equals(".DS_Store", ignoreCase = true)
                                            ) {
                                                zis.closeEntry()
                                                continue
                                            }
                                            val stagedOut = stageResolver.resolveFile(rel, createParentDirs = true)
                                                ?: throw IOException("Unsafe zip entry: ${ze.name}")
                                            stagedOut.parentFile?.mkdirs()
                                            BufferedOutputStream(FileOutputStream(stagedOut), 256 * 1024).use { fos ->
                                                while (true) {
                                                    val n = zis.read(buf)
                                                    if (n < 0) break
                                                    fos.write(buf, 0, n)
                                                    stagedBytes += n
                                                    if (stagedBytes - lastSpaceCheck >= 4L * 1024L * 1024L) {
                                                        lastSpaceCheck = stagedBytes
                                                        if (StatFs(workParent.absolutePath).availableBytes < SAVE_SPACE_MARGIN_BYTES) {
                                                            throw IOException(noSpaceMsg)
                                                        }
                                                    }
                                                }
                                            }
                                            zis.closeEntry()
                                            stagedCount++
                                        }
                                    }
                                }
                                decodedOk = true
                                break
                            } catch (e: IllegalArgumentException) {
                                lastZipErr = e
                            }
                        }
                        if (!decodedOk) {
                            throw lastZipErr ?: IOException("Unable to decode archive entries")
                        }
                    }
                    if (stagedCount <= 0) throw IOException("Archive contains no valid save files")

                    val payloadRoot = unwrapSaveStageDir(stageDir)
                    val canonSave = dir.canonicalFile
                    val canonSavePrefix = canonSave.path + File.separator
                    val liveResolver = ArchiveExtractor.CaseInsensitivePathResolver(canonSave)
                    val stagedFiles = payloadRoot.walkTopDown()
                        .filter { f ->
                            if (!f.isFile) return@filter false
                            val relPath = f.relativeTo(payloadRoot).path.replace('\\', '/')
                            !relPath.split('/').any { it.equals("__macosx", ignoreCase = true) } &&
                                !f.name.equals(".DS_Store", ignoreCase = true) &&
                                !f.name.equals("Thumbs.db", ignoreCase = true) &&
                                !f.name.equals("desktop.ini", ignoreCase = true) &&
                                !f.name.startsWith("._")
                        }
                        .toList()
                    val planned = ArrayList<Triple<File, File, List<File>>>(stagedFiles.size)
                    for (src in stagedFiles) {
                        val rel = ArchiveExtractor.sanitizeRelPath(src.relativeTo(payloadRoot).path) ?: continue
                        val variants = liveResolver.findCaseVariants(rel)
                        val dst = if (variants.isNotEmpty()) variants[0] else {
                            liveResolver.resolveFile(rel, createParentDirs = false)?.canonicalFile ?: continue
                        }
                        if (!dst.path.startsWith(canonSavePrefix)) continue
                        planned.add(Triple(src, dst, variants))
                    }
                    if (planned.isEmpty()) throw IOException("Archive contains no valid save files")

                    val movedToRollback = ArrayList<Pair<File, File>>()
                    val backedUpPaths = HashSet<String>()
                    val writtenTargets = LinkedHashSet<File>()
                    var appliedCount = 0

                    fun moveFile(from: File, to: File) {
                        val toParent = to.parentFile ?: throw IOException("Missing parent")
                        toParent.mkdirs()
                        if (from.renameTo(to)) return
                        val tmp = File(toParent, ".${to.name}.$stamp.tmp")
                        try {
                            from.copyTo(tmp, overwrite = true, bufferSize = 256 * 1024)
                            if (!tmp.renameTo(to)) {
                                tmp.copyTo(to, overwrite = true, bufferSize = 256 * 1024)
                                tmp.delete()
                            }
                            from.delete()
                        } catch (t: Throwable) {
                            runCatching { tmp.delete() }
                            throw t
                        }
                    }

                    try {
                        for ((src, dst, variants) in planned) {
                            for (variant in variants) {
                                if (variant.isFile && backedUpPaths.add(variant.path)) {
                                    val origRel = variant.relativeTo(canonSave).path.replace('\\', '/')
                                    val bak = File(rollbackDir, origRel)
                                    moveFile(variant, bak)
                                    movedToRollback.add(bak to variant)
                                }
                            }
                            writtenTargets.add(dst)
                            moveFile(src, dst)
                            appliedCount++
                        }
                    } catch (applyErr: Throwable) {
                        rollbackAttempted = true
                        rollbackComplete = true
                        for (written in writtenTargets) runCatching { if (written.exists()) written.delete() }
                        for ((bak, origLive) in movedToRollback.asReversed()) {
                            val restored = runCatching {
                                origLive.parentFile?.mkdirs()
                                if (origLive.exists()) origLive.delete()
                                bak.renameTo(origLive) || run { bak.copyTo(origLive, overwrite = true, bufferSize = 256 * 1024); bak.delete(); true }
                            }.getOrDefault(false)
                            if (!restored) rollbackComplete = false
                        }
                        throw applyErr
                    }

                    runOnUiThread {
                        safeDismissProgress(dlg)
                        if (!isFinishing && !isDestroyed) {
                            refresh()
                            Toast.makeText(this, getString(R.string.save_import_done_toast, appliedCount), Toast.LENGTH_SHORT).show()
                        }
                    }
                } catch (e: Exception) {
                    runOnUiThread {
                        safeDismissProgress(dlg)
                        if (!isFinishing && !isDestroyed) {
                            refresh()
                            val detail = e.message?.takeIf { it.isNotBlank() }
                            val msg = if (detail != null) {
                                getString(R.string.import_failed, detail)
                            } else {
                                getString(R.string.save_import_failed_toast)
                            }
                            Toast.makeText(this, msg, Toast.LENGTH_LONG).show()
                        }
                    }
                } finally {
                    runCatching { stageDir.deleteRecursively() }
                    if (!rollbackAttempted || rollbackComplete) {
                        runCatching { rollbackDir.deleteRecursively() }
                    }
                    globalTxInProgress.set(false)
                }
            }
        } catch (_: RejectedExecutionException) {
            globalTxInProgress.set(false)
            safeDismissProgress(dlg)
        }
    }

    private class SaveItemViewHolder(
        val title: TextView,
        val meta: TextView,
        val chip1: TextView?,
        val chip2: TextView?,
        val chip3: TextView?
    ) {
        var boundTone: UiKit.Tone? = null
    }

    private inner class SaveFileAdapter : BaseAdapter() {
        override fun getCount(): Int = files.size
        override fun getItem(position: Int): SaveFileItem = files[position]
        override fun getItemId(position: Int): Long = position.toLong()

        override fun getView(position: Int, convertView: View?, parent: ViewGroup): View {
            val view: View
            val holder: SaveItemViewHolder
            if (convertView != null && convertView.tag is SaveItemViewHolder) {
                view = convertView
                holder = view.tag as SaveItemViewHolder
            } else {
                view = LayoutInflater.from(this@SaveManagerActivity)
                    .inflate(R.layout.list_item_entry, parent, false)
                holder = SaveItemViewHolder(
                    title = view.findViewById(R.id.title),
                    meta = view.findViewById(R.id.meta),
                    chip1 = view.findViewById(R.id.chip1),
                    chip2 = view.findViewById(R.id.chip2),
                    chip3 = view.findViewById(R.id.chip3)
                )
                holder.chip2?.visibility = View.GONE
                holder.chip3?.visibility = View.GONE
                view.tag = holder
            }
            val item = getItem(position)
            holder.title.text = item.relativePath
            val metaBase = "${ElfRuntimeUtils.formatSize(item.sizeBytes)} · ${dateFmt.format(Date(item.lastModifiedMs))}"
            holder.meta.text =
                if (!item.scenarioName.isNullOrBlank()) "${item.scenarioName} · $metaBase" else metaBase
            holder.chip1?.let { chip ->
                chip.visibility = View.VISIBLE
                chip.text = item.tagLabel
                if (holder.boundTone != item.tagTone) {
                    if (item.tagTone == UiKit.Tone.PRIMARY) {
                        UiKit.styleAccentChip(chip, entry.accentColor)
                    } else {
                        UiKit.styleChip(chip, item.tagTone)
                    }
                    holder.boundTone = item.tagTone
                }
            }
            return view
        }
    }
}
