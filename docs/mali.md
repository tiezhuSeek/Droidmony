# Which Mali GPUs can run it

**The Immortalis-G925 works: tested by [adamk324](https://github.com/adamk324) on their own Xiaomi 15T Pro.** It is the only Mali phone tried so far (state 2026-12-28). The others below are expectations, not promises. If you try one, please report it, whether it works or not.

![HarmonyOS 7 on the Xiaomi 15T Pro: setup guide, home screen, editing it, a panel over it, settings](mali-g925.jpg)

*Taken on that phone on 2026-12-28. The name of the Wi-Fi is painted over.*

To find your GPU: Android's settings name the chip under "About phone", and Droidmony shows it on the page "Requirements".

## Works, tested

| GPU | Phone | What works | Not tried yet |
|---|---|---|---|
| **Immortalis-G925 MC12** | **Xiaomi 15T Pro**, Dimensity 9400+, 12 GB, Android 17, kernel 6.6 | Start, setup guide, lock screen, home screen, settings, sound of the start | Browser, camera, films, a long run |
| **Mali-G715 / Immortalis-G715s** | **Pixel 8 / Pixel 8 Pro (Tensor G3), Pixel 9 Pro (Tensor G4)**, Android 17, kernel 6.1 | `PANVK_KBASE_TILER_IR=0` workaround avoids `vkCreateDevice` subqueue timeouts; Pixel 8 / 9 Pro reach the setup guide | Home screen, apps, camera, films, a long run |

On Tensor G3 and Tensor G4, PanVK times out on subqueues 1/2 when three command streams share a queue group. Droidmony sets `PANVK_KBASE_TILER_IR=0` on these SoCs so each subqueue gets its own group. This also disables incremental rendering, so heavy scenes that fill the tiler heap may still fail. See [panvk-kbase-android #46](https://github.com/zenithblue-oss/panvk-kbase-android/issues/46) and [Droidmony PR #94](https://github.com/NarYuki/Droidmony/pull/94).

## May work, by phone

These GPUs take their work the same way as the G925 (a "command stream frontend"), which is what Droidmony's fences for Mali need (`drivers/kbase.h`), and the driver, PanVK, knows them. For those marked with * the makers of the [patches for Arm's kernel driver](https://github.com/zenithblue-oss/panvk-kbase-android) report that their own driver tests passed; that was with Android, not with HarmonyOS.

| Mali GPU | Chips | Phones and tablets, for example |
|---|---|---|
| G1-Ultra*, G1-Premium, G1-Pro | Dimensity 9500 | vivo X300, OPPO Find X9 |
| G925*, G725, G625 | Dimensity 9400, 9400+ | vivo X200, OPPO Find X8, Galaxy Tab S11 |
| G720*, G620 | Dimensity 9300, 9300+, 8400 | Xiaomi 14T Pro, vivo X100, POCO X7 Pro, Galaxy Tab S10+ |
| G715*, G615* | Dimensity 9200, 9200+, 8300, 7300; Tensor G3, G4 | Xiaomi 13T Pro, Xiaomi 14T, POCO X6 Pro, Pixel 8, Pixel 9 |
| G710*, G610 | Dimensity 9000, 8000, 8100, 8200, 7200; Tensor G2 | Xiaomi 13T, Redmi Note 13 Pro+, Pixel 7 |
| G310 | few phones | |

The same model can be sold with different chips: look at the chip, not only at the name. Phones with little memory or a small GPU (7200, 7300) may start and still be too slow to use.

What decides beside the GPU: Android 12, Linux 4.19 or newer, 13 GB of free storage, and enough memory: about 150 processes run, they took some 3 to 4 GB on the phone above. Another maker's memory allocator can bring surprises of its own; MediaTek's did ([how it works](how-it-works.md)).

**A first start on another Mali phone can restart the phone.** That happened here once, before the fault was found. Save what is open in other apps.

## Does not work

| Mali | Why |
|---|---|
| G78, G77, G68, G57 (Pixel 6, Galaxy S21 with Exynos, Helio G99 and many cheaper phones) | They take their work in another way (a "job manager"). PanVK knows them, but the fences of `drivers/kbase.h` do not exist there; something else would have to be written |
| G76, G72, G71, G52, G51, G31 | The same, and they are slow for HarmonyOS' glass effects |
| G510 | Not in the driver's table of models |
| T series | Too old: no Vulkan driver for them |

The app only looks whether there is a Mali. On one of the last table it says that the chip is fine, and HarmonyOS then stops at the logo.
