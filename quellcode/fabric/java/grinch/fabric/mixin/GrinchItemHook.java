package grinch.fabric.mixin;

import grinch.fabric.GrinchClient;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

@Mixin(targets = "net.minecraft.class_1799", remap = false)
abstract class GrinchItemHook {
    @Inject(method = "method_7965()I", at = @At("HEAD"), cancellable = true, remap = false, require = 0)
    private void grinch$noBounce(CallbackInfoReturnable<Integer> ci) {
        if (GrinchClient.off(GrinchClient.NO_ITEM_BOUNCE)) ci.setReturnValue(0);
    }
}
