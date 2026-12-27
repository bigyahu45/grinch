#include "internal/internal.h"
#include "core/interop/mcapi.h"

#include "internal/glfw_api.h"
#include "core/client.h"
#include "modules/own_liquids.h"
#include <exception>
#include <vector>

namespace {
void reportFailure(JNIEnv* env, const char* message) {
  if (env->ExceptionCheck()) return;
  jclass error = env->FindClass("java/lang/IllegalStateException");
  if (error) env->ThrowNew(error, message);
}
}

extern "C" JNIEXPORT void JNICALL Java_grinch_fabric_GrinchClient_nativeStart(
    JNIEnv* env, jclass, jobject loader, jlongArray glfwFunctions) {
  using namespace grinch::jvm;
  if (attached) return;
  // Addresses of the game's own GLFW functions, resolved by LWJGL (see internal/glfw_api.h).
  jsize count = glfwFunctions ? env->GetArrayLength(glfwFunctions) : 0;
  std::vector<jlong> addresses(static_cast<size_t>(count));
  if (count > 0) env->GetLongArrayRegion(glfwFunctions, 0, count, addresses.data());
  if (!grinch::glfw::bind(reinterpret_cast<const int64_t*>(addresses.data()), count)) {
    reportFailure(env, "Grinch could not resolve the game's GLFW functions.");
    return;
  }
  if (!loader || env->GetJavaVM(&vm) != JNI_OK) {
    reportFailure(env, "Grinch could not bind to Fabric's JVM.");
    return;
  }
  jclass loaderClass = env->FindClass("java/lang/ClassLoader");
  if (!loaderClass) return;
  gLoadClass = env->GetMethodID(loaderClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
  if (!gLoadClass) return;
  gClassLoader = env->NewGlobalRef(loader);
  if (!gClassLoader) {
    reportFailure(env, "Grinch could not retain Fabric's class loader.");
    return;
  }
  attached = true;
}

extern "C" JNIEXPORT jint JNICALL Java_grinch_fabric_GrinchClient_nativeFrame(JNIEnv* env, jclass) {
  using namespace grinch::internal;
  if (!grinch::jvm::attached) return static_cast<jint>(PresentStatus::Failed);
  grinch::jvm::env = env;
  try {
    return static_cast<jint>(presentFrame());
  } catch (const std::exception& e) {
    grinch::dlogf("fabric: frame failed: %s", e.what());
    reportFailure(env, "Grinch's native presenter failed. See the debug log.");
  } catch (...) {
    reportFailure(env, "Grinch's native presenter failed.");
  }
  return static_cast<jint>(PresentStatus::Failed);
}

extern "C" JNIEXPORT void JNICALL Java_grinch_fabric_GrinchClient_nativeCameraUpdated(
    JNIEnv* env, jclass, jobject camera) {
  if (!grinch::internal::acceptsInput()) return;
  grinch::jvm::env = env;
  grinch::internal::gameAdapter().updateFreecamCamera(camera);
}

extern "C" JNIEXPORT jboolean JNICALL Java_grinch_fabric_GrinchClient_nativeTurnCamera(
    JNIEnv* env, jclass, jobject entity, jdouble dx, jdouble dy) {
  if (!grinch::internal::acceptsInput()) return JNI_FALSE;
  grinch::jvm::env = env;
  return grinch::internal::gameAdapter().turnFreecam(entity, dx, dy) ? JNI_TRUE : JNI_FALSE;
}

// Our bucket was emptied. In singleplayer the server thread runs the same code: only the client's counts.
extern "C" JNIEXPORT void JNICALL Java_grinch_fabric_GrinchClient_nativeBucketEmptied(
    JNIEnv*, jclass, jint x, jint y, jint z) {
  if (grinch::internal::acceptsInput()) grinch::bh::liquids::placed(x, y, z);
}

// The game is about to draw its chat (focused: the opened one). True: the Chat module draws it instead.
extern "C" JNIEXPORT jboolean JNICALL Java_grinch_fabric_GrinchClient_nativeHideChat(
    JNIEnv*, jclass, jboolean focused) {
  if (!grinch::internal::acceptsInput()) return JNI_FALSE;
  if (focused) {
    grinch::client().gameChatMs.store(grinch::nowMs());
    return JNI_FALSE;
  }
  const grinch::Module* chat = grinch::client().mm().byId("chat");
  return chat && chat->enabled.load() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jint JNICALL Java_grinch_fabric_GrinchClient_nativeRenderFlags(JNIEnv*, jclass) {
  return grinch::internal::acceptsInput() ? grinch::client().renderFlags() : 0;
}

extern "C" JNIEXPORT void JNICALL Java_grinch_fabric_GrinchClient_nativeAmbience(JNIEnv* env, jclass, jintArray out) {
  std::array<int, 6> a{};
  if (grinch::internal::acceptsInput()) a = grinch::client().ambience();
  static_assert(sizeof(jint) == sizeof(int));
  env->SetIntArrayRegion(out, 0, (jsize)a.size(), reinterpret_cast<const jint*>(a.data()));
}

extern "C" JNIEXPORT jobjectArray JNICALL Java_grinch_fabric_GrinchClient_nativeAliases(JNIEnv* env, jclass) {
  static jobjectArray last = nullptr; // rebuilt only when the list changed
  static std::vector<std::pair<std::string, std::string>> shown;
  const auto& now = grinch::client().aliases;
  if (!grinch::internal::acceptsInput() || now.empty()) return nullptr;
  if (last && now == shown) return last;
  jclass str = env->FindClass("java/lang/String");
  jobjectArray out = str ? env->NewObjectArray((jsize)now.size() * 2, str, nullptr) : nullptr;
  if (!out) return nullptr;
  for (size_t i = 0; i < now.size(); i++) {
    jstring a = env->NewStringUTF(now[i].first.c_str()), b = env->NewStringUTF(now[i].second.c_str());
    env->SetObjectArrayElement(out, (jsize)i * 2, a);
    env->SetObjectArrayElement(out, (jsize)i * 2 + 1, b);
    env->DeleteLocalRef(a);
    env->DeleteLocalRef(b);
  }
  if (last) env->DeleteGlobalRef(last);
  last = (jobjectArray)env->NewGlobalRef(out);
  shown = now;
  return last;
}

extern "C" JNIEXPORT void JNICALL Java_grinch_fabric_GrinchClient_nativeNotify(
    JNIEnv* env, jclass, jstring message) {
  if (!message || !grinch::internal::acceptsInput()) return;
  const char* text = env->GetStringUTFChars(message, nullptr);
  if (!text) return;
  grinch::client().notify(text, grinch::theme::GREEN, 20.f);
  env->ReleaseStringUTFChars(message, text);
}

extern "C" JNIEXPORT void JNICALL Java_grinch_fabric_GrinchClient_nativeStop(JNIEnv* env, jclass) {
  using namespace grinch::jvm;
  if (!attached) return;
  grinch::jvm::env = env;
  try {
    grinch::internal::stopPresentation();
  } catch (...) {
    reportFailure(env, "Grinch's native presenter could not shut down.");
  }
  env->DeleteGlobalRef(gClassLoader);
  gClassLoader = nullptr;
  attached = false;
}
