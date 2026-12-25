package grinch.fabric.mixin;

import grinch.fabric.GrinchClient;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

@Mixin(targets = "net.minecraft.class_11653", remap = false)
abstract class GrinchLoadingHook {
    @Inject(method = "method_72902()Z", at = @At("HEAD"), cancellable = true, remap = false, require = 0)
    private void grinch$shortLoading(CallbackInfoReturnable<Boolean> ci) {
        if (GrinchClient.off(GrinchClient.SHORT_LOADING)) ci.setReturnValue(true);
    }
}
