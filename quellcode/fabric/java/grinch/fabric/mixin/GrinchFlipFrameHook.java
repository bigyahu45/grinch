package grinch.fabric.mixin;

import grinch.fabric.GrinchClient;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "com.mojang.blaze3d.systems.RenderSystem", remap = false)
abstract class GrinchFlipFrameHook {
    // 1.21.11 production intermediary descriptor. At HEAD the game frame is complete and
    // flipFrame has not swapped yet (independent of other mods redirecting glfwSwapBuffers).
    @Inject(
        method = "flipFrame(Lnet/minecraft/class_1041;Lnet/minecraft/class_10219;)V",
        at = @At("HEAD"),
        remap = false
    )
    private static void grinch$renderBeforePresent(CallbackInfo ci) {
        GrinchClient.beforePresent();
    }
}
