package grinch.fabric.mixin;

import grinch.fabric.GrinchClient;
import net.minecraft.class_703;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "net.minecraft.class_702", remap = false)
abstract class GrinchParticleHook {
    @Inject(method = "method_3058(Lnet/minecraft/class_703;)V", at = @At("HEAD"), cancellable = true, remap = false, require = 0)
    private void grinch$noParticles(class_703 particle, CallbackInfo ci) {
        if (GrinchClient.off(GrinchClient.NO_PARTICLES)) ci.cancel();
    }
}
