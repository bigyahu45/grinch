package grinch.fabric.mixin;

import grinch.fabric.GrinchClient;
import net.minecraft.class_1309;
import net.minecraft.class_1937;
import net.minecraft.class_2338;
import net.minecraft.class_3965;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

@Mixin(targets = "net.minecraft.class_1755", remap = false)
abstract class GrinchBucketHook {
    @Inject(
        method = "method_7731(Lnet/minecraft/class_1309;Lnet/minecraft/class_1937;Lnet/minecraft/class_2338;Lnet/minecraft/class_3965;)Z",
        at = @At("RETURN"),
        remap = false,
        require = 0
    )
    private void grinch$emptied(class_1309 user, class_1937 world, class_2338 pos, class_3965 hit, CallbackInfoReturnable<Boolean> cir) {
        if (Boolean.TRUE.equals(cir.getReturnValue())) {
            GrinchClient.bucketEmptied(pos.method_10263(), pos.method_10264(), pos.method_10260());
        }
    }
}
