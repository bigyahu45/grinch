package grinch.fabric.mixin;

import grinch.fabric.GrinchClient;
import net.minecraft.class_4587;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "net.minecraft.class_757", remap = false)
abstract class GrinchHurtCamHook {
    @Inject(method = "method_3198(Lnet/minecraft/class_4587;F)V", at = @At("HEAD"), cancellable = true, remap = false, require = 0)
    private void grinch$noHurtCam(class_4587 pose, float tick, CallbackInfo ci) {
        if (GrinchClient.off(GrinchClient.NO_HURT_CAM)) ci.cancel();
    }
}
