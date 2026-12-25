package grinch.fabric.mixin;

import grinch.fabric.GrinchClient;
import net.minecraft.class_1058;
import net.minecraft.class_4587;
import net.minecraft.class_4597;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "net.minecraft.class_4603", remap = false)
abstract class GrinchFireHook {
    @Inject(method = "method_23070(Lnet/minecraft/class_4587;Lnet/minecraft/class_4597;Lnet/minecraft/class_1058;)V", at = @At("HEAD"), cancellable = true, remap = false, require = 0)
    private static void grinch$noFire(class_4587 pose, class_4597 buffers, class_1058 sprite, CallbackInfo ci) {
        if (GrinchClient.off(GrinchClient.NO_FIRE)) ci.cancel();
    }
}
