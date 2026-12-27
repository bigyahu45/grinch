package grinch.fabric.mixin;

import grinch.fabric.Ambience;
import net.minecraft.class_4184;
import net.minecraft.class_638;
import net.minecraft.class_7285;
import net.minecraft.class_9779;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

@Mixin(targets = "net.minecraft.class_11398", remap = false)
abstract class GrinchFogHook {
    @Inject(method = "method_42591(Lnet/minecraft/class_7285;Lnet/minecraft/class_4184;Lnet/minecraft/class_638;FLnet/minecraft/class_9779;)V", at = @At("RETURN"), cancellable = false, remap = false, require = 0)
    private void grinch$distance(class_7285 fog, class_4184 camera, class_638 level, float range, class_9779 time, CallbackInfo ci) {
        Ambience.fog(fog);
    }

    @Inject(method = "method_71654(Lnet/minecraft/class_638;Lnet/minecraft/class_4184;IF)I", at = @At("RETURN"), cancellable = true, remap = false, require = 0)
    private void grinch$color(class_638 level, class_4184 camera, int range, float tick, CallbackInfoReturnable<Integer> ci) {
        ci.setReturnValue(Ambience.fogColor(ci.getReturnValue()));
    }
}
