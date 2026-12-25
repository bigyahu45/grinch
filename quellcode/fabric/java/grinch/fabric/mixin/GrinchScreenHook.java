package grinch.fabric.mixin;

import grinch.fabric.GrinchClient;
import net.minecraft.class_332;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "net.minecraft.class_437", remap = false)
abstract class GrinchScreenHook {
    @Inject(method = "method_52752(Lnet/minecraft/class_332;)V", at = @At("HEAD"), cancellable = true, remap = false, require = 0)
    private void grinch$noTint(class_332 context, CallbackInfo ci) {
        if (GrinchClient.off(GrinchClient.NO_BACKGROUND_TINT)) ci.cancel();
    }
}
