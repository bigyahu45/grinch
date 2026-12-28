// Read-only 1.21.11 chunk/light access for the activity modules.
// Additional intermediary names verified against Yarn 1.21.11+build.6 v2:
// e8112359716235dc4fd7f0bd4a6162fd728e0d1067d9fa02f289edaaccd37718
// All calls run inside mc::frameBegin/frameEnd on the existing render thread.
#include "core/interop/mcapi.h"
#include <algorithm>
#include <unordered_map>

namespace grinch::mc::activity_jni {
namespace N = ::mc;
using namespace grinch::activity;
static bool clearError() {
  if (!jvm::env->ExceptionCheck()) return false;
  jvm::env->ExceptionClear(); return true;
}
struct LocalFrame {
  bool ok;
  LocalFrame() : ok(jvm::env && jvm::env->PushLocalFrame(128) == JNI_OK) { if (!ok && jvm::env) clearError(); }
  ~LocalFrame() { if (ok) jvm::env->PopLocalFrame(nullptr); }
};
struct Api {
  bool attempted = false;
  unsigned capabilities = 0;
  jclass cl = nullptr, cache = nullptr, storage = nullptr, chunk = nullptr, pos = nullptr, height = nullptr;
  jclass section = nullptr, pc = nullptr, data = nullptr, packed = nullptr, palette = nullptr, block = nullptr, blockState = nullptr;
  jclass light = nullptr, lightType = nullptr, view = nullptr, sectionPos = nullptr, nibble = nullptr;
  jclass array = nullptr, uuid = nullptr, living = nullptr, tameable = nullptr, chat = nullptr, text = nullptr, gui = nullptr;
  jclass level = nullptr, registryClass = nullptr, blockPos = nullptr, animal = nullptr;
  jfieldID end = nullptr, blockRegistry = nullptr;
  jfieldID boundsFields[6] = {};
  jfieldID chunkSource = nullptr, cacheStorage = nullptr, chunks = nullptr, chunkPos = nullptr, px = nullptr, pz = nullptr;
  jfieldID sections = nullptr, states = nullptr, containerData = nullptr, paletteField = nullptr, bitStorage = nullptr;
  jfieldID packedBits = nullptr, packedData = nullptr, packedPerLong = nullptr;
  jfieldID lightProvider = nullptr, blockLight = nullptr, nibbleBytes = nullptr, nibbleDefault = nullptr, entityUuid = nullptr;
  jmethodID arrayLength = nullptr, arrayGet = nullptr, minSection = nullptr, layer = nullptr, lightSection = nullptr, makeSection = nullptr;
  jmethodID paletteGet = nullptr, paletteSize = nullptr, rawId = nullptr, blockOf = nullptr;
  jmethodID sectionCount = nullptr, dimension = nullptr, registryKey = nullptr, shortName = nullptr, isAir = nullptr;
  jmethodID at = nullptr, makeBlockPos = nullptr, shape = nullptr, shapeEmpty = nullptr, bounds = nullptr, sectionEmpty = nullptr;
  jmethodID stateText = nullptr, stateLight = nullptr, blockEntity = nullptr, spawnerOf = nullptr, keyId = nullptr, customName = nullptr, textString = nullptr;
  jmethodID serverEntry = nullptr, localServer = nullptr, worldData = nullptr, levelName = nullptr;
  jfieldID spawnDelay = nullptr, serverAddress = nullptr;
  jclass spawnerEntity = nullptr;
  jmethodID uuidHigh = nullptr, uuidLow = nullptr, baby = nullptr, owner = nullptr, literal = nullptr, addMessage = nullptr, getChat = nullptr;
};
static Api api;
static jclass cls(const char* name) { return jvm::classGlobal(name); }
static jfieldID field(jclass c, const char* name, const char* sig) {
  if (!c) return nullptr; auto id = jvm::env->GetFieldID(c, name, sig); clearError(); return id;
}
static jmethodID method(jclass c, const char* name, const char* sig, bool stat = false) {
  if (!c) return nullptr;
  auto id = stat ? jvm::env->GetStaticMethodID(c, name, sig) : jvm::env->GetMethodID(c, name, sig);
  clearError(); return id;
}
static bool init() {
  if (api.attempted) return api.capabilities != 0;
  if (!jvm::env || !jvm::attached) return false;
  api.attempted = true;
  api.cl = cls(N::Cl::kClass); api.cache = cls(N::Ccs::kClass); api.storage = cls(N::Ccs2::kClass);
  api.chunk = cls(N::Cka::kClass); api.pos = cls(N::Cpx::kClass); api.height = cls("net.minecraft.class_5539");
  api.array = cls("java.util.concurrent.atomic.AtomicReferenceArray");
  api.chunkSource = field(api.cl, N::Cl::f_chunkSource, N::Cl::fd_chunkSource);
  api.cacheStorage = field(api.cache, N::Ccs::f_storage, N::Ccs::fd_storage);
  api.chunks = field(api.storage, N::Ccs2::f_chunks, N::Ccs2::fd_chunks);
  api.chunkPos = field(api.chunk, N::Cka::f_chunkPos, N::Cka::fd_chunkPos);
  api.px = field(api.pos, N::Cpx::f_x, N::Cpx::fd_x); api.pz = field(api.pos, N::Cpx::f_z, N::Cpx::fd_z);
  api.arrayLength = method(api.array, "length", "()I"); api.arrayGet = method(api.array, "get", "(I)Ljava/lang/Object;");
  api.minSection = method(api.height, "method_32891", "()I");
  api.sectionCount = method(api.height, "method_32890", "()I");
  api.level = cls("net.minecraft.class_1937");
  api.dimension = method(api.level, "method_27983", "()Lnet/minecraft/class_5321;");
  if (api.level) {
    api.end = jvm::env->GetStaticFieldID(api.level, "field_25181", "Lnet/minecraft/class_5321;");
    clearError();
  }
  if (api.chunkSource && api.cacheStorage && api.chunks && api.chunkPos && api.px && api.pz && api.arrayLength && api.arrayGet && api.minSection)
    api.capabilities |= LoadedChunks;
  api.light = cls("net.minecraft.class_3568"); api.lightType = cls("net.minecraft.class_1944"); api.view = cls("net.minecraft.class_3562");
  api.sectionPos = cls("net.minecraft.class_4076"); api.nibble = cls("net.minecraft.class_2804");
  api.lightProvider = field(api.cache, "field_3677", "Lnet/minecraft/class_3568;");
  api.blockLight = api.lightType ? jvm::env->GetStaticFieldID(api.lightType, "field_9282", "Lnet/minecraft/class_1944;") : nullptr; clearError();
  api.layer = method(api.light, "method_15562", "(Lnet/minecraft/class_1944;)Lnet/minecraft/class_3562;");
  api.lightSection = method(api.view, "method_15544", "(Lnet/minecraft/class_4076;)Lnet/minecraft/class_2804;");
  api.makeSection = method(api.sectionPos, "method_18676", "(III)Lnet/minecraft/class_4076;", true);
  api.nibbleBytes = field(api.nibble, "field_12783", "[B"); api.nibbleDefault = field(api.nibble, "field_44635", "I");
  if ((api.capabilities & LoadedChunks) && api.lightProvider && api.blockLight && api.layer && api.lightSection && api.makeSection && api.nibbleBytes && api.nibbleDefault)
    api.capabilities |= BlockLight;
  api.section = cls(N::Lcs::kClass); api.pc = cls(N::Pc::kClass); api.data = cls(N::Pcd::kClass);
  api.sectionEmpty = method(api.section, "method_38292", "()Z");
  api.packed = cls(N::Sbs::kClass); api.palette = cls(N::Pal::kClass); api.block = cls(N::Block::kClass); api.blockState = cls(N::Bsb::kClass);
  api.sections = field(api.chunk, N::Cka::f_sections, N::Cka::fd_sections);
  api.states = field(api.section, N::Lcs::f_states, N::Lcs::fd_states);
  api.containerData = field(api.pc, N::Pc::f_data, N::Pc::fd_data);
  api.paletteField = field(api.data, N::Pcd::f_palette, N::Pcd::fd_palette); api.bitStorage = field(api.data, N::Pcd::f_storage, N::Pcd::fd_storage);
  api.packedBits = field(api.packed, N::Sbs::f_bits, N::Sbs::fd_bits); api.packedData = field(api.packed, N::Sbs::f_data, N::Sbs::fd_data);
  api.packedPerLong = field(api.packed, N::Sbs::f_valuesPerLong, N::Sbs::fd_valuesPerLong);
  api.paletteGet = method(api.palette, N::Pal::m_valueFor, N::Pal::md_valueFor); api.paletteSize = method(api.palette, N::Pal::m_getSize, N::Pal::md_getSize);
  api.rawId = method(api.block, "method_9507", "(Lnet/minecraft/class_2680;)I", true);
  api.blockOf = method(api.blockState, N::Bsb::m_getBlock, N::Bsb::md_getBlock);
  api.registryClass = cls(N::Reg::kClass);
  if (api.registryClass) {
    api.blockRegistry = jvm::env->GetStaticFieldID(api.registryClass, N::Reg::sf_BLOCK, N::Reg::sfd_BLOCK);
    clearError();
  }
  api.registryKey = method(cls(N::Rgy::kClass), N::Rgy::m_getKey, N::Rgy::md_getKey);
  api.shortName = method(cls(N::Rl::kClass), N::Rl::m_toShortString, N::Rl::md_toShortString);
  api.isAir = method(api.blockState, N::Bsb::m_isAir, N::Bsb::md_isAir);
  api.blockPos = cls(N::Bp::kClass);
  api.makeBlockPos = method(api.blockPos, "<init>", "(III)V");
  api.at = method(cls(N::Bg::kClass), N::Bg::m_getBlockState, N::Bg::md_getBlockState);
  api.shape = method(api.blockState, "method_26218", "(Lnet/minecraft/class_1922;Lnet/minecraft/class_2338;)Lnet/minecraft/class_265;");
  auto voxel = cls("net.minecraft.class_265");
  api.shapeEmpty = method(voxel, "method_1110", "()Z");
  api.bounds = method(voxel, "method_1107", "()Lnet/minecraft/class_238;");
  auto aabb = cls(N::Ab::kClass);
  const char* fields[] = {N::Ab::f_minX, N::Ab::f_minY, N::Ab::f_minZ, N::Ab::f_maxX, N::Ab::f_maxY, N::Ab::f_maxZ};
  for (size_t i = 0; i < 6; ++i) api.boundsFields[i] = field(aabb, fields[i], "D");
  if ((api.capabilities & LoadedChunks) && api.sections && api.states && api.containerData && api.paletteField && api.bitStorage && api.packedBits && api.packedData && api.packedPerLong && api.paletteGet && api.paletteSize && api.rawId && api.blockOf)
    api.capabilities |= RedstoneStates;
  api.stateText = method(api.blockState, "toString", "()Ljava/lang/String;");
  api.stateLight = method(api.blockState, "method_26213", "()I");
  api.blockEntity = method(api.level, "method_8321", "(Lnet/minecraft/class_2338;)Lnet/minecraft/class_2586;");
  api.spawnerEntity = cls("net.minecraft.class_2636");
  api.spawnerOf = method(api.spawnerEntity, "method_11390", "()Lnet/minecraft/class_1917;");
  api.spawnDelay = field(cls("net.minecraft.class_1917"), "field_9154", "I");
  api.keyId = method(cls("net.minecraft.class_5321"), "method_29177", "()Lnet/minecraft/class_2960;");
  api.customName = method(cls(N::Ent::kClass), "method_5797", "()Lnet/minecraft/class_2561;");
  api.textString = method(cls(N::Cmp::kClass), "getString", "()Ljava/lang/String;");
  auto game = cls("net.minecraft.class_310");
  api.serverEntry = method(game, "method_1558", "()Lnet/minecraft/class_642;");
  api.localServer = method(game, "method_1576", "()Lnet/minecraft/class_1132;");
  api.serverAddress = field(cls("net.minecraft.class_642"), "field_3761", "Ljava/lang/String;");
  api.worldData = method(cls("net.minecraft.class_1132"), "method_27728", "()Lnet/minecraft/class_5219;");
  api.levelName = method(cls("net.minecraft.class_5219"), "method_150", "()Ljava/lang/String;");
  api.uuid = cls("java.util.UUID"); api.living = cls(N::Liv::kClass); api.tameable = cls("net.minecraft.class_1321");
  api.animal = cls("net.minecraft.class_1429");
  api.entityUuid = field(cls(N::Ent::kClass), N::Ent::f_uuid, N::Ent::fd_uuid);
  api.uuidHigh = method(api.uuid, "getMostSignificantBits", "()J"); api.uuidLow = method(api.uuid, "getLeastSignificantBits", "()J");
  api.baby = method(api.living, "method_6109", "()Z"); api.owner = method(api.tameable, "method_6171", "(Lnet/minecraft/class_1309;)Z");
  api.chat = cls(N::Cc::kClass); api.text = cls(N::Cmp::kClass); api.gui = cls(N::Gui::kClass);
  api.literal = method(api.text, "method_43470", "(Ljava/lang/String;)Lnet/minecraft/class_5250;", true);
  api.addMessage = method(api.chat, "method_1812", "(Lnet/minecraft/class_2561;)V");
  api.getChat = method(api.gui, N::Gui::m_getChat, N::Gui::md_getChat);
  dlogf("activity: read-only chunk capabilities 0x%x", api.capabilities);
  return api.capabilities != 0;
}
static jobject worldArray(jobject lv, jobject* source = nullptr) {
  auto* e = jvm::env;
  if (!lv || !(api.capabilities & LoadedChunks)) return nullptr;
  jobject cache = e->GetObjectField(lv, api.chunkSource);
  if (clearError() || !cache) return nullptr;
  if (source) *source = cache;
  jobject storage = e->GetObjectField(cache, api.cacheStorage);
  if (clearError() || !storage) return nullptr;
  jobject array = e->GetObjectField(storage, api.chunks);
  if (clearError()) return nullptr;
  return array;
}
static std::unordered_map<uint64_t, int> indices;
static jweak lastWorld = nullptr;
static uint64_t epoch = 0;
static uint64_t lastProtocol = 0;
static std::unordered_map<int, std::string> blockNames;
static uint64_t worldEpoch() {
  auto* e = jvm::env; if (!e) return 0;
  LocalFrame frame; if (!frame.ok) return 0;
  jobject current = level(), old = lastWorld ? e->NewLocalRef(lastWorld) : nullptr;
  uint64_t protocol = activityProtocolRevision();
  if (!e->IsSameObject(current, old) || protocol != lastProtocol) {
    if (lastWorld) e->DeleteWeakGlobalRef(lastWorld);
    lastWorld = current ? e->NewWeakGlobalRef(current) : nullptr;
    ++epoch; indices.clear(); blockNames.clear(); lastProtocol = protocol;
  }
  return epoch;
}
static jobject indexedChunk(jobject array, Chunk requested) {
  auto at = indices.find(key(requested));
  if (!array || at == indices.end()) return nullptr;
  auto* e = jvm::env;
  int size = e->CallIntMethod(array, api.arrayLength);
  if (clearError() || at->second >= size) return nullptr;
  jobject chunk = e->CallObjectMethod(array, api.arrayGet, (jint)at->second);
  if (clearError() || !chunk) return nullptr;
  jobject pos = e->GetObjectField(chunk, api.chunkPos);
  if (clearError() || !pos || e->GetIntField(pos, api.px) != requested.x || e->GetIntField(pos, api.pz) != requested.z)
    return nullptr;
  return chunk;
}
static SectionRange levelSections(jobject lv) {
  if (!lv || !api.minSection || !api.sectionCount) return {0, 0};
  auto* e = jvm::env;
  int bottom = e->CallIntMethod(lv, api.minSection);
  if (clearError()) return {0, 0};
  int count = e->CallIntMethod(lv, api.sectionCount);
  if (clearError() || bottom < -128 || bottom >= 128 || count <= 0 || count > 128 || bottom + count > 128)
    return {0, 0};
  return {bottom, bottom + count};
}
static SectionRange primeRange(jobject lv) {
  auto range = levelSections(lv);
  auto* e = jvm::env;
  if (lv && api.dimension && api.end) {
    jobject dimension = e->CallObjectMethod(lv, api.dimension);
    if (!clearError() && dimension) {
      jobject end = e->GetStaticObjectField(api.level, api.end);
      if (!clearError() && e->IsSameObject(dimension, end)) return range;
    }
  }
  range.end = std::min(range.end, 0);
  return range;
}
struct SectionPalette {
  jobject palette = nullptr;
  std::array<uint32_t, 4096> cells{};
};
static bool readPalette(jobject section, SectionPalette& out) {
  auto* e = jvm::env;
  jobject pc = e->GetObjectField(section, api.states);
  jobject data = pc ? e->GetObjectField(pc, api.containerData) : nullptr;
  jobject palette = data ? e->GetObjectField(data, api.paletteField) : nullptr;
  jobject storage = data ? e->GetObjectField(data, api.bitStorage) : nullptr;
  if (clearError() || !palette || !storage) return false;
  int count = e->CallIntMethod(palette, api.paletteSize);
  if (clearError() || count < 1 || count > 1048576) return false;
  std::vector<uint64_t> words;
  int bits = 0;
  if (e->IsInstanceOf(storage, api.packed)) {
    bits = e->GetIntField(storage, api.packedBits); int perLong = e->GetIntField(storage, api.packedPerLong);
    auto dataArray = (jlongArray)e->GetObjectField(storage, api.packedData);
    if (clearError() || !dataArray || bits < 1 || bits > 32 || perLong != 64 / bits) return false;
    int n = e->GetArrayLength(dataArray);
    if (n < (4096 + perLong - 1) / perLong || n > 4096) return false;
    words.resize(size_t(n)); e->GetLongArrayRegion(dataArray, 0, n, reinterpret_cast<jlong*>(words.data())); if (clearError()) return false;
  } else if (count != 1) return false;
  out.palette = palette;
  return decodePalette(words, bits, out.cells) &&
    std::all_of(out.cells.begin(), out.cells.end(), [count](uint32_t i) { return i < unsigned(count); });
}
static std::string registryName(jobject state, jobject registry) {
  auto* e = jvm::env;
  if (!state || !registry) return {};
  jobject block = e->CallObjectMethod(state, api.blockOf);
  if (clearError() || !block) return {};
  jobject id = e->CallObjectMethod(registry, api.registryKey, block);
  if (clearError() || !id) return {};
  auto name = (jstring)e->CallObjectMethod(id, api.shortName);
  return clearError() ? std::string() : jvm::toStr(name);
}
static jobject registryObject() {
  if (!api.blockRegistry || !api.registryKey || !api.shortName) return nullptr;
  jobject registry = jvm::env->GetStaticObjectField(api.registryClass, api.blockRegistry);
  return clearError() ? nullptr : registry;
}
static bool blockStates(jobject section, SectionSample& out) {
  if (!section) { out.blocksValid = true; return true; }
  auto* e = jvm::env;
  SectionPalette palette;
  if (!readPalette(section, palette)) return false;
  struct State { int id = 0; bool redstone = false; };
  std::unordered_map<uint32_t, State> states;
  jobject registry = registryObject();
  if (!registry) return false;
  bool any = false;
  for (auto i : palette.cells) {
    if (states.count(i)) continue;
    LocalFrame cell; if (!cell.ok) return false;
    jobject state = e->CallObjectMethod(palette.palette, api.paletteGet, (jint)i);
    if (clearError() || !state) return false;
    int id = e->CallStaticIntMethod(api.block, api.rawId, state);
    if (clearError()) return false;
    auto name = registryName(state, registry);
    if (name.empty()) return false;
    bool isRedstone = redstoneBlock(std::move(name));
    states[i] = {id, isRedstone}; any |= isRedstone;
  }
  if (!any) { out.blocksValid = true; return true; }
  for (int index = 0; index < 4096; ++index) {
    auto p = palette.cells[size_t(index)];
    if (states[p].redstone) out.redstone.push_back({uint16_t(index), states[p].id});
  }
  out.blocksValid = true; return true;
}
} // namespace grinch::mc::activity_jni

namespace grinch::mc {
void fillActivityIdentity(jobject entity, jobject self, EntityInfo& out) {
  using namespace activity_jni;
  if (!activity_jni::init() || !entity) return;
  auto* e = jvm::env;
  LocalFrame frame; if (!frame.ok) return;
  if (api.entityUuid && api.uuidHigh && api.uuidLow) {
    if (jobject uuid = e->GetObjectField(entity, api.entityUuid)) {
      out.uuidHigh = uint64_t(e->CallLongMethod(uuid, api.uuidHigh)); out.uuidLow = uint64_t(e->CallLongMethod(uuid, api.uuidLow));
    }
    clearError();
  }
  out.animal = api.animal && e->IsInstanceOf(entity, api.animal);
  if (api.baby && e->IsInstanceOf(entity, api.living)) { out.baby = e->CallBooleanMethod(entity, api.baby) != 0; clearError(); }
  if (self && api.owner && e->IsInstanceOf(entity, api.tameable)) { out.ownedPet = e->CallBooleanMethod(entity, api.owner, self) != 0; clearError(); }
}
}

namespace grinch::mc {
std::string customName(jobject entity) {
  using namespace activity_jni;
  LocalFrame frame;
  if (!frame.ok || !activity_jni::init() || !entity || !api.customName || !api.textString) return {};
  jobject name = jvm::env->CallObjectMethod(entity, api.customName);
  if (clearError() || !name) return {};
  auto text = (jstring)jvm::env->CallObjectMethod(name, api.textString);
  return clearError() || !text ? std::string() : jvm::toStr(text);
}
}

namespace grinch {
unsigned InternalGame::activityCapabilities() {
  mc::activity_jni::init();
  return mc::activity_jni::api.capabilities | (mc::activityObserverStatus() == 2 ? activity::IncomingPackets : 0u);
}
uint64_t InternalGame::activityWorld() { return mc::activity_jni::worldEpoch(); }
activity::SectionRange InternalGame::primeSections() {
  using namespace mc::activity_jni;
  LocalFrame frame;
  return frame.ok && init() ? primeRange(mc::level()) : activity::SectionRange{};
}
void InternalGame::activityObserver(bool enabled) { mc::setActivityObserver(enabled); }
bool InternalGame::activityEvents(uint64_t& cursor, std::vector<activity::Event>& out, bool& gap) {
  using namespace mc::activity_jni;
  if (!init() || !mc::readActivityEvents(cursor, out, gap)) return false;
  LocalFrame frame; if (!frame.ok) return false;
  auto* e = jvm::env;
  jobject lv = mc::level();
  int bottom = lv ? e->CallIntMethod(lv, api.minSection) - 1 : -5;
  if (clearError() || bottom < -129 || bottom > 128) return false;
  for (auto& event : out) if (event.kind == activity::EventKind::Light || event.kind == activity::EventKind::LightBaseline) event.section += bottom;
  return true;
}
bool InternalGame::loadedActivityChunks(std::vector<activity::Chunk>& out) {
  using namespace mc::activity_jni;
  out.clear(); if (!init() || !(api.capabilities & activity::LoadedChunks)) return false;
  worldEpoch(); LocalFrame frame; if (!frame.ok) return false;
  auto* e = jvm::env; jobject lv = mc::level(), array = worldArray(lv);
  if (!array) return false;
  int size = e->CallIntMethod(array, api.arrayLength);
  if (clearError() || size < 0 || size > 16384) return false;
  indices.clear();
  for (int i = 0; i < size; ++i) {
    LocalFrame item; if (!item.ok) return false;
    jobject chunk = e->CallObjectMethod(array, api.arrayGet, (jint)i);
    if (clearError()) return false;
    if (!chunk) continue;
    jobject pos = e->GetObjectField(chunk, api.chunkPos);
    if (clearError() || !pos) continue;
    activity::Chunk c{e->GetIntField(pos, api.px), e->GetIntField(pos, api.pz)};
    if (clearError() || !activity::validChunk(c)) continue;
    if (indices.emplace(activity::key(c), i).second) out.push_back(c);
  }
  std::sort(out.begin(), out.end(), [](auto a, auto b) { return a.x == b.x ? a.z < b.z : a.x < b.x; });
  return true;
}
bool InternalGame::readActivityChunk(activity::Chunk requested, activity::ChunkSample& out) {
  using namespace mc::activity_jni;
  out = {};
  if (!activity::validChunk(requested) || !init()) return false;
  uint64_t identity = worldEpoch();
  LocalFrame frame; if (!frame.ok) return false;
  auto* e = jvm::env; jobject lv = mc::level(), cache = nullptr, array = worldArray(lv, &cache);
  jobject chunk = indexedChunk(array, requested);
  if (!chunk || !cache) return false;
  auto range = primeRange(lv);
  jobjectArray sections = (api.capabilities & activity::RedstoneStates) ? (jobjectArray)e->GetObjectField(chunk, api.sections) : nullptr;
  if (clearError()) return false;
  int sectionCount = sections ? e->GetArrayLength(sections) : 0;
  jobject lightView = nullptr;
  if (api.capabilities & activity::BlockLight) {
    jobject provider = e->GetObjectField(cache, api.lightProvider), type = e->GetStaticObjectField(api.lightType, api.blockLight);
    if (provider && type) lightView = e->CallObjectMethod(provider, api.layer, type);
    if (clearError()) return false;
  }
  out.chunk = requested; out.world = identity; out.at = nowMs();
  for (int y = range.begin; y < range.end; ++y) {
    LocalFrame sectionFrame; if (!sectionFrame.ok) return false;
    activity::SectionSample sample; sample.y = y;
    if (lightView) {
      jobject sectionPos = e->CallStaticObjectMethod(api.sectionPos, api.makeSection, (jint)requested.x, (jint)y, (jint)requested.z);
      jobject nibble = sectionPos ? e->CallObjectMethod(lightView, api.lightSection, sectionPos) : nullptr;
      if (!clearError()) {
        sample.lightValid = true;
        if (nibble) {
          auto bytes = (jbyteArray)e->GetObjectField(nibble, api.nibbleBytes);
          if (clearError()) sample.lightValid = false;
          else if (bytes) {
            if (e->GetArrayLength(bytes) != 2048) sample.lightValid = false;
            else { e->GetByteArrayRegion(bytes, 0, 2048, reinterpret_cast<jbyte*>(sample.light.data())); if (clearError()) sample.lightValid = false; }
          } else {
            int value = e->GetIntField(nibble, api.nibbleDefault);
            if (clearError() || value < 0 || value > 15) sample.lightValid = false; else sample.light.fill(uint8_t(value * 17));
          }
        }
      }
    }
    int index = y - range.begin;
    if (sections && index >= 0 && index < sectionCount) {
      jobject section = e->GetObjectArrayElement(sections, index);
      if (!clearError()) blockStates(section, sample);
    }
    out.sections.push_back(std::move(sample));
  }
  return true;
}

bool InternalGame::readChunkBlocks(activity::Chunk requested, finder::ChunkBlocks& out) {
  using namespace mc::activity_jni;
  out.chunk = requested; out.table.clear(); out.spawners.clear();
  if (!activity::validChunk(requested) || !init() || !(api.capabilities & activity::RedstoneStates) || !api.isAir) return false;
  worldEpoch();
  LocalFrame frame; if (!frame.ok) return false;
  auto* e = jvm::env; jobject lv = mc::level(), cache = nullptr, array = worldArray(lv, &cache);
  jobject chunk = indexedChunk(array, requested), registry = registryObject();
  if (!chunk || !registry) return false;
  auto range = levelSections(lv);
  auto sections = (jobjectArray)e->GetObjectField(chunk, api.sections);
  if (clearError() || !sections) return false;
  const int have = e->GetArrayLength(sections);
  jobject lightView = nullptr;
  if ((api.capabilities & activity::BlockLight) && cache) {
    jobject provider = e->GetObjectField(cache, api.lightProvider), type = e->GetStaticObjectField(api.lightType, api.blockLight);
    if (provider && type) lightView = e->CallObjectMethod(provider, api.layer, type);
    if (clearError()) lightView = nullptr;
  }
  static std::unordered_map<int, finder::BlockInfo> known; // by state id, the same for the whole game
  std::unordered_map<int, uint16_t> local;
  auto entry = [&](int raw, finder::BlockInfo info) {
    auto at = local.find(raw);
    if (at != local.end()) return at->second;
    out.table.push_back(std::move(info));
    return local.emplace(raw, uint16_t(out.table.size() - 1)).first->second;
  };
  const uint16_t air = entry(-1, {"air", "", 0});
  out.sections.resize(size_t(std::max(0, range.end - range.begin)));
  for (int y = range.begin; y < range.end; ++y) {
    LocalFrame sectionFrame; if (!sectionFrame.ok) return false;
    auto& s = out.sections[size_t(y - range.begin)];
    s.y = y; s.blocks = s.lightValid = false; s.fresh = 0;
    if (lightView && api.makeSection) {
      jobject at = e->CallStaticObjectMethod(api.sectionPos, api.makeSection, (jint)requested.x, (jint)y, (jint)requested.z);
      jobject nibble = at ? e->CallObjectMethod(lightView, api.lightSection, at) : nullptr;
      if (!clearError()) {
        auto bytes = nibble ? (jbyteArray)e->GetObjectField(nibble, api.nibbleBytes) : nullptr;
        if (bytes && e->GetArrayLength(bytes) == 2048) e->GetByteArrayRegion(bytes, 0, 2048, reinterpret_cast<jbyte*>(s.light.data()));
        else s.light.fill(uint8_t(nibble ? std::clamp<int>(e->GetIntField(nibble, api.nibbleDefault), 0, 15) * 17 : 0));
        s.lightValid = !clearError();
      }
    }
    if (y - range.begin >= have) continue;
    jobject data = e->GetObjectArrayElement(sections, y - range.begin);
    if (clearError() || !data) continue;
    if (api.sectionEmpty && e->CallBooleanMethod(data, api.sectionEmpty) && !clearError()) { s.cells.fill(air); s.blocks = true; continue; }
    clearError();
    SectionPalette palette;
    if (!readPalette(data, palette)) continue;
    std::unordered_map<uint32_t, uint16_t> map;
    bool ok = true;
    auto resolve = [&](uint32_t i) -> uint16_t {
      auto have = map.find(i);
      if (have != map.end()) return have->second;
      LocalFrame item; if (!item.ok) { ok = false; return 0; }
      jobject state = e->CallObjectMethod(palette.palette, api.paletteGet, (jint)i);
      if (clearError() || !state) { ok = false; return 0; }
      const int raw = e->CallStaticIntMethod(api.block, api.rawId, state);
      if (clearError()) { ok = false; return 0; }
      auto info = known.find(raw);
      if (info == known.end()) {
        finder::BlockInfo b;
        b.name = registryName(state, registry);
        if (b.name.empty()) { ok = false; return 0; }
        if (b.name == "kelp" || b.name == "deepslate" || b.name == "bee_nest" || b.name == "beehive")
          if (auto text = api.stateText ? (jstring)e->CallObjectMethod(state, api.stateText) : nullptr) b.props = jvm::toStr(text);
        clearError();
        if (api.stateLight) { int l = e->CallIntMethod(state, api.stateLight); if (!clearError()) b.light = uint8_t(std::clamp(l, 0, 15)); }
        info = known.emplace(raw, std::move(b)).first;
      }
      return map.emplace(i, entry(raw, info->second)).first->second;
    };
    for (size_t c = 0; c < 4096 && ok; ++c) s.cells[c] = c && palette.cells[c] == palette.cells[c - 1] ? s.cells[c - 1] : resolve(palette.cells[c]);
    if (!ok) continue;
    s.blocks = true;
    // The generator fills a section that starts out as air, so air is the first palette entry. Saving
    // writes the palette anew in the order of the blocks: then the first entry is the first block.
    const int size = e->CallIntMethod(palette.palette, api.paletteSize);
    if (!clearError() && size >= 2 && size <= 256) {
      const bool airFirst = out.table[resolve(0)].name == "air";
      if (ok) s.fresh = !airFirst ? -1 : palette.cells[0] != 0 ? 1 : 0;
    }
  }
  if (api.blockEntity && api.spawnerOf && api.spawnDelay && api.makeBlockPos)
    for (size_t t = 0; t < out.table.size(); ++t) if (out.table[t].name == "spawner")
      for (auto& s : out.sections) if (s.blocks) for (int c = 0; c < 4096; ++c) if (s.cells[size_t(c)] == t && out.spawners.size() < 32) {
        LocalFrame item; if (!item.ok) return true;
        finder::Spawner sp{requested.x * 16 + (c & 15), s.y * 16 + (c >> 8), requested.z * 16 + ((c >> 4) & 15), 20};
        jobject at = e->NewObject(api.blockPos, api.makeBlockPos, (jint)sp.x, (jint)sp.y, (jint)sp.z);
        jobject entity = at ? e->CallObjectMethod(lv, api.blockEntity, at) : nullptr;
        if (clearError() || !entity || !e->IsInstanceOf(entity, api.spawnerEntity)) continue;
        if (jobject logic = e->CallObjectMethod(entity, api.spawnerOf)) sp.delay = e->GetIntField(logic, api.spawnDelay);
        if (!clearError()) out.spawners.push_back(sp);
      }
  return true;
}

std::string InternalGame::worldName() {
  using namespace mc::activity_jni;
  LocalFrame frame; if (!frame.ok || !init()) return {};
  auto* e = jvm::env; jobject lv = mc::level(), game = mc::mc();
  if (!lv || !game) return {};
  std::string name;
  if (jobject server = api.localServer ? e->CallObjectMethod(game, api.localServer) : nullptr) {
    jobject data = api.worldData ? e->CallObjectMethod(server, api.worldData) : nullptr;
    auto text = data && api.levelName ? (jstring)e->CallObjectMethod(data, api.levelName) : nullptr;
    if (!clearError() && text) name = "singleplayer " + jvm::toStr(text);
  } else if (!clearError() && api.serverEntry) {
    jobject entry = e->CallObjectMethod(game, api.serverEntry);
    auto text = !clearError() && entry && api.serverAddress ? (jstring)e->GetObjectField(entry, api.serverAddress) : nullptr;
    if (!clearError() && text) name = jvm::toStr(text);
  }
  jobject key = api.dimension ? e->CallObjectMethod(lv, api.dimension) : nullptr;
  jobject id = !clearError() && key && api.keyId ? e->CallObjectMethod(key, api.keyId) : nullptr;
  auto text = !clearError() && id && api.shortName ? (jstring)e->CallObjectMethod(id, api.shortName) : nullptr;
  if (clearError() || !text) return {};
  return (name.empty() ? "unknown" : name) + "/" + jvm::toStr(text);
}

void InternalGame::blockScanSections(const Vec3& center, int radius, std::vector<BlockScanSection>& out) {
  using namespace mc::activity_jni;
  out.clear();
  std::vector<activity::Chunk> loaded;
  if (!loadedActivityChunks(loaded) || !(api.capabilities & activity::RedstoneStates)) return;
  LocalFrame frame; if (!frame.ok) return;
  auto range = levelSections(mc::level());
  int bottom = std::max(range.begin, activity::chunkAt(double(center.y) - radius));
  int top = std::min(range.end - 1, activity::chunkAt(double(center.y) + radius));
  int left = activity::chunkAt(double(center.x) - radius), right = activity::chunkAt(double(center.x) + radius);
  int back = activity::chunkAt(double(center.z) - radius), front = activity::chunkAt(double(center.z) + radius);
  for (auto chunk : loaded) {
    if (chunk.x < left || chunk.x > right || chunk.z < back || chunk.z > front) continue;
    for (int y = bottom; y <= top; ++y) out.push_back({chunk, y});
  }
}

void InternalGame::scanBlockSection(BlockScanSection section, const BlockScanTargets& targets, std::vector<Vec3>& out) {
  using namespace mc::activity_jni;
  out.clear();
  if (!(api.capabilities & activity::RedstoneStates)) return;
  LocalFrame frame; if (!frame.ok) return;
  auto* e = jvm::env;
  jobject lv = mc::level(), chunk = indexedChunk(worldArray(lv), section.chunk);
  auto range = levelSections(lv);
  if (!chunk || !range.contains(section.y)) return;
  auto sections = (jobjectArray)e->GetObjectField(chunk, api.sections);
  int index = section.y - range.begin;
  if (clearError() || !sections || index >= e->GetArrayLength(sections)) return;
  jobject data = e->GetObjectArrayElement(sections, index);
  if (clearError() || !data || !api.isAir) return;
  if (api.sectionEmpty) {
    bool empty = e->CallBooleanMethod(data, api.sectionEmpty);
    if (clearError() || empty) return;
  }
  SectionPalette palette;
  jobject registry = registryObject();
  if (!registry || !readPalette(data, palette)) return;
  std::unordered_map<uint32_t, bool> selected;
  bool matches = false;
  for (auto i : palette.cells) {
    if (selected.count(i)) continue;
    LocalFrame entry; if (!entry.ok) return;
    jobject state = e->CallObjectMethod(palette.palette, api.paletteGet, (jint)i);
    if (clearError() || !state) return;
    int raw = e->CallStaticIntMethod(api.block, api.rawId, state);
    if (clearError()) return;
    auto name = blockNames.find(raw);
    if (name == blockNames.end()) {
      bool air = e->CallBooleanMethod(state, api.isAir);
      if (clearError()) return;
      if (blockNames.size() >= 8192) blockNames.clear();
      name = blockNames.emplace(raw, air ? std::string() : registryName(state, registry)).first;
    }
    bool match = targets.count(name->second) != 0;
    selected.emplace(i, match);
    matches |= match;
  }
  if (!matches) return;
  for (int cell = 0; cell < 4096; ++cell) {
    if (selected.at(palette.cells[cell]))
      out.emplace_back(float(section.chunk.x * 16 + (cell & 15)), float(section.y * 16 + (cell >> 8)),
                       float(section.chunk.z * 16 + ((cell >> 4) & 15)));
  }
}

bool InternalGame::blockScanBox(const Vec3& cell, const BlockScanTargets& targets, Box3& box, uint32_t& color) {
  using namespace mc::activity_jni;
  LocalFrame frame; if (!frame.ok || !api.at || !api.makeBlockPos || !api.isAir) return false;
  auto* e = jvm::env;
  jobject lv = mc::level();
  if (!lv || !indexedChunk(worldArray(lv), {activity::chunkAt(cell.x), activity::chunkAt(cell.z)})) return false;
  jobject p = e->NewObject(api.blockPos, api.makeBlockPos, (jint)cell.x, (jint)cell.y, (jint)cell.z);
  if (clearError() || !p) return false;
  jobject state = e->CallObjectMethod(lv, api.at, p);
  if (clearError() || !state) return false;
  bool air = e->CallBooleanMethod(state, api.isAir);
  if (clearError() || air) return false;
  auto target = targets.find(registryName(state, registryObject()));
  if (target == targets.end()) return false;
  color = target->second;
  box = {cell, cell + Vec3(1, 1, 1)};
  if (!api.shape || !api.shapeEmpty || !api.bounds || std::any_of(std::begin(api.boundsFields), std::end(api.boundsFields), [](auto id) { return !id; }))
    return true;
  jobject shape = e->CallObjectMethod(state, api.shape, lv, p);
  if (clearError() || !shape) return true;
  bool empty = e->CallBooleanMethod(shape, api.shapeEmpty);
  if (clearError() || empty) return true;
  jobject bounds = e->CallObjectMethod(shape, api.bounds);
  if (clearError() || !bounds) return true;
  float v[6];
  for (size_t i = 0; i < 6; ++i) v[i] = float(e->GetDoubleField(bounds, api.boundsFields[i]));
  if (!clearError()) box = {cell + Vec3(v[0], v[1], v[2]), cell + Vec3(v[3], v[4], v[5])};
  return true;
}
bool InternalGame::localMessage(const std::string& message) {
  using namespace mc::activity_jni;
  init(); if (!api.literal || !api.addMessage || !api.getChat) return false;
  LocalFrame frame; if (!frame.ok) return false;
  auto* e = jvm::env; jobject client = mc::mc(); if (!client) return false;
  auto guiField = field(cls(::mc::Mc::kClass), ::mc::Mc::f_gui, ::mc::Mc::fd_gui);
  jobject gui = guiField ? e->GetObjectField(client, guiField) : nullptr;
  jobject chat = gui ? e->CallObjectMethod(gui, api.getChat) : nullptr;
  if (clearError() || !chat) return false;
  jstring text = e->NewStringUTF(message.substr(0, 2048).c_str());
  jobject component = text ? e->CallStaticObjectMethod(api.text, api.literal, text) : nullptr;
  if (clearError() || !component) return false;
  e->CallVoidMethod(chat, api.addMessage, component);
  return !clearError();
}
} // namespace grinch
