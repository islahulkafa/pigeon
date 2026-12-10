package app.pigeon.ui.theme

import android.content.Context
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

object ThemePreferences {
    private const val PREFS_NAME = "pigeon_ui_prefs"
    private const val KEY_THEME_MODE = "theme_mode"

    private val _themeMode = MutableStateFlow(PigeonThemeMode.System)
    val themeMode: StateFlow<PigeonThemeMode> = _themeMode.asStateFlow()

    fun init(context: Context) {
        val prefs = context.applicationContext.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        val raw = prefs.getString(KEY_THEME_MODE, PigeonThemeMode.System.name)
        _themeMode.value = PigeonThemeMode.entries.firstOrNull { it.name == raw } ?: PigeonThemeMode.System
    }

    fun setThemeMode(context: Context, mode: PigeonThemeMode) {
        _themeMode.value = mode
        context.applicationContext
            .getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit()
            .putString(KEY_THEME_MODE, mode.name)
            .apply()
    }
}
