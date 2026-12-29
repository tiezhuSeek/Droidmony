# PowerVR: Google Tensor G5

The Pixel 10 phones have a PowerVR (Imagination DXT-48-1536), no Mali. Mesa has no driver of its own for it, so Droidmony takes the one Android has: HarmonyOS' Vulkan calls go over a bridge to a small Android program of the app, which hands them to Android's Vulkan (`drivers/vkbridge/`, [how it works](how-it-works.md#the-gpu)).

**Nothing has to be copied from the phone.** No vendor library, no firmware of the GPU and no root is needed. Android's driver is made for Android's C library and could not be loaded into a program of HarmonyOS; over the bridge it stays where it is. HarmonyOS itself opens neither `/dev/dri/renderD128` nor `/dev/pvr_sync`.

## Tried on

| Phone | Android's GPU driver | By | What works |
|---|---|---|---|
| Pixel 10 (`frankel`), Android 17, kernel 6.12 | 26.1@6967606 | [lijy91](https://github.com/lijy91) | Setup guide, home screen, blur, settings, sound, video, browser |
| Pixel 10 Pro XL | 26.1@6967606 | [lycastar](https://github.com/lycastar) | Home screen, 114 to 120 pictures a second with the blurred notification shade, vibration |

Both reports are in [#51](https://github.com/NarYuki/Droidmony/pull/51). Other phones with a PowerVR may work if Android offers Vulkan 1.2; none has been tried.

## Which driver draws

It is chosen by itself: `/dev/kgsl-3d0` gives Turnip, `/dev/mali0` PanVK, everything else the bridge. To choose another one, write its name into `/vendor/etc/gpu_backend` in the container's root shell and start HarmonyOS again:

```sh
echo tensor-g5 > /vendor/etc/gpu_backend
```

| Name | Driver |
|---|---|
| `auto`, or no file | by the phone |
| `tensor-g5`, `powervr`, `android` | Android's own, over the bridge |
| `mali`, `panvk` | PanVK |
| `adreno`, `turnip` | Turnip |

The name has to be the first word; lines that begin with `#` are remarks. A name that is not known, or a driver this phone cannot use, is left aside with a warning, and the choice is made by the phone. `DRI_PRIME`, `VK_ICD_FILENAMES`, `EGL_PLATFORM` and `MESA_LOADER_DRIVER_OVERRIDE` are not needed.

## When there is no picture

| Where | What |
|---|---|
| Droidmony's page about the failed start | the last errors out of `mesa.log`, if the program that draws has crashed |
| `/data/log/mesa.log` in the container | `MSH: error:` and why the driver or the bridge did not start |
| HarmonyOS' log, tag `mshvk` | `GPU driver: android (by itself)`: which one was chosen, and how |
| Android's log, tag `AndroidVk` | the GPU and its driver's version; why the Android side did not start |

`adb logcat -s AndroidVk msh` shows Android's side while HarmonyOS starts.

* **"does not answer within 8 s"** or **"did not start"**: look at `AndroidVk`. If nothing is there either, Android may have ended the program: is the limit on processes lifted?
* **Wrong or missing icons, a browser that stands still**: possibly a fault of the GPU driver like those worked around in `drivers/vkbridge/host.cc`. Report the driver's version from the line `GPU PowerVR ...` along with it.
* `tests/pvr.cc` tries the driver and the bridge without HarmonyOS; its head says how.
