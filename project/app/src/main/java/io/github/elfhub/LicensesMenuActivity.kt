package io.github.elfhub

import android.content.Intent
import android.os.Bundle
import android.view.MenuItem
import android.widget.ListView
import android.widget.SimpleAdapter

class LicensesMenuActivity : ThemedActivity() {
    class Entry(val displayName: String, val fileName: String, val url: String)

    private val entries: ArrayList<Entry> = arrayListOf(
        Entry("ElfHub", "elfhub", "Native AI5WIN / AI6WIN Android Launcher"),
        Entry("ai5-sdl2", "ai5-sdl2", "https://github.com/nunuhara/ai5-sdl2"),
        Entry("AliceHub UI", "alicehub", "Material You Launcher Framework"),
        Entry("SDL2", "SDL", "https://www.libsdl.org/"),
        Entry("FreeType", "freetype", "https://freetype.org/"),
        Entry("libogg", "libogg", "https://xiph.org/ogg/"),
        Entry("libvorbis", "libvorbis", "https://xiph.org/vorbis/"),
        Entry("libarchive", "libarchive", "https://www.libarchive.org/"),
        Entry("XZ Utils (liblzma)", "xz", "https://tukaani.org/xz/"),
        Entry("miniz & stb", "miniz_stb", "Public Domain / MIT")
    )

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_licenses_menu)
        actionBar?.setDisplayHomeAsUpEnabled(true)

        val items = entries.map { mapOf("name" to it.displayName, "url" to it.url) }
        val listView = findViewById<ListView>(R.id.list)
        listView.adapter = SimpleAdapter(
            this, items, R.layout.list_item_entry,
            arrayOf("name", "url"), intArrayOf(R.id.title, R.id.meta)
        )
        listView.setOnItemClickListener { _, _, pos, _ ->
            val intent = Intent(this, LicensesActivity::class.java).apply {
                putExtra(LicensesActivity.EXTRA_DISPLAY_NAME, entries[pos].displayName)
                putExtra(LicensesActivity.EXTRA_FILE_NAME, entries[pos].fileName)
            }
            startActivity(intent)
        }
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean {
        if (item.itemId == android.R.id.home) {
            finish()
            return true
        }
        return super.onOptionsItemSelected(item)
    }
}
