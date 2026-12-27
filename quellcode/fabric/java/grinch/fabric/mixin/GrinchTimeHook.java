package grinch.fabric.mixin;

import grinch.fabric.Ambience;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

@Mixin(targets = "net.minecraft.class_1937", remap = false)
abstract class GrinchTimeHook {
    @Inject(method = "method_8532()J", at = @At("RETURN"), cancellable = true, remap = false, require = 0)
    private void grinch$time(CallbackInfoReturnable<Long> ci) {
        long real = ci.getReturnValue(), shown = Ambience.dayTime(this, real);
        if (shown != real) ci.setReturnValue(shown);
    }
}
