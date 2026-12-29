package droidmony

/** What Mesa needs in the environment before HarmonyOS starts. */
object Graphics {
    private val tensorMali = setOf("Tensor G3", "Tensor G4")

    fun environment(soc: String, mali: Boolean, adrenoHint: () -> Int): Map<String, String> = when {
        // On Tensor G3 / G4 (Mali-G715 / Immortalis-G715s, kbase CSF) only the first stream in a
        // shared queue group progresses; give each subqueue its own group or vkCreateDevice times out.
        mali && soc in tensorMali -> mapOf("PANVK_KBASE_TILER_IR" to "0")
        adrenoHint() == 1 -> mapOf("FD_DEV_FEATURES" to "enable_tp_ubwc_flag_hint=1")
        else -> emptyMap()
    }
}
