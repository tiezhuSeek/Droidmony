package moe.n4tsu.ash

/** Settings for the driver HarmonyOS draws with, determined on Android's side. */
object Gpu {
    @JvmStatic private external fun hint(): Int
    /** For the environment HarmonyOS is started with; sets workarounds for known Tensor Mali and Adreno 740 driver quirks. */
    @JvmStatic fun environment(): Map<String, String> = try {
        val soc = android.os.Build.SOC_MODEL
        val mali = java.io.File("/dev/mali0").exists()
        val env = droidmony.Graphics.environment(soc, mali) {
            System.loadLibrary("gpu"); val h = hint()
            if (h >= 0) android.util.Log.i("msh", "Adreno 740: Android's driver ${if (h == 1) "sets" else "does not set"} the hint for compressed pictures")
            h
        }
        if ("PANVK_KBASE_TILER_IR" in env) android.util.Log.i("msh", "$soc: setting PANVK_KBASE_TILER_IR=${env["PANVK_KBASE_TILER_IR"]} for PanVK")
        env
    } catch (e: Throwable) { android.util.Log.w("msh", "gpu", e); emptyMap() }
}
