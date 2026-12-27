package grinch.fabric.mixin;

import grinch.fabric.Ambience;
import net.minecraft.class_12076;
import net.minecraft.class_4184;
import net.minecraft.class_638;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "net.minecraft.class_9975", remap = false)
abstract class GrinchSkyHook {
    @Inject(method = "method_74926(Lnet/minecraft/class_638;FLnet/minecraft/class_4184;Lnet/minecraft/class_12076;)V", at = @At("RETURN"), cancellable = false, remap = false, require = 0)
    private void grinch$sky(class_638 level, float tick, class_4184 camera, class_12076 sky, CallbackInfo ci) {
        Ambience.sky(sky);
    }
}
