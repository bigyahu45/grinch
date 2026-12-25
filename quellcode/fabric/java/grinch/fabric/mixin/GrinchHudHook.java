package grinch.fabric.mixin;

import grinch.fabric.GrinchClient;
import net.minecraft.class_332;
import net.minecraft.class_9779;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "net.minecraft.class_329", remap = false)
abstract class GrinchHudHook {
    @Inject(method = "method_55803(Lnet/minecraft/class_332;Lnet/minecraft/class_9779;)V", at = @At("HEAD"), cancellable = true, remap = false, require = 0)
    private void grinch$noScoreboard(class_332 context, class_9779 delta, CallbackInfo ci) {
        if (GrinchClient.off(GrinchClient.NO_SCOREBOARD)) ci.cancel();
    }

    @Inject(method = "method_55801(Lnet/minecraft/class_332;Lnet/minecraft/class_9779;)V", at = @At("HEAD"), cancellable = true, remap = false, require = 0)
    private void grinch$noTitle(class_332 context, class_9779 delta, CallbackInfo ci) {
        if (GrinchClient.off(GrinchClient.NO_TITLE)) ci.cancel();
    }

    @Inject(method = "method_1749(Lnet/minecraft/class_332;)V", at = @At("HEAD"), cancellable = true, remap = false, require = 0)
    private void grinch$noItemName(class_332 context, CallbackInfo ci) {
        if (GrinchClient.off(GrinchClient.NO_HOTBAR_TEXT)) ci.cancel();
    }
}
