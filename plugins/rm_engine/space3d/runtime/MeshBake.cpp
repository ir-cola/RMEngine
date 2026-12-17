#include "rm_engine/space3d/runtime/MeshBake.h"

#include "base/ByteChunks.h"
#include "rm_engine/space3d/runtime/ClipPack.h"
#include "rm_engine/space3d/runtime/MeshLod.h"

#include <algorithm>
#include <cstring>
#include <format>

namespace rm::space3d {

namespace {

constexpr char kMagic[8] = {'R', 'M', 'M', 'E', 'S', 'H', 0, 0};
constexpr char kClipMagic[8] = {'R', 'M', 'C', 'L', 'I', 'P', 0, 0};
constexpr char kLodMagic[8] = {'R', 'M', 'L', 'O', 'D', 'S', 0, 0};
constexpr uint32_t kLodCacheFormat = 1;

// チャンクの書き方・読み方は base/ByteChunks.h (地形の焼いた形と同じ)。ここは 3D の値の書き方を足すだけ。
class Out : public ByteWriter {
public:
    void Color4(const Color& c) {
        Put(c.r);
        Put(c.g);
        Put(c.b);
        Put(c.a);
    }
    void V3(Vec3 v) {
        Put(v.x);
        Put(v.y);
        Put(v.z);
    }
    void Q(Quat q) {
        Put(q.x);
        Put(q.y);
        Put(q.z);
        Put(q.w);
    }
};

class In : public ByteReader {
public:
    using ByteReader::ByteReader;
    bool Color4(Color& c) { return Get(c.r) && Get(c.g) && Get(c.b) && Get(c.a); }
    bool V3(Vec3& v) { return Get(v.x) && Get(v.y) && Get(v.z); }
    bool Q(Quat& q) { return Get(q.x) && Get(q.y) && Get(q.z) && Get(q.w); }
};

// 自動の LOD の段 (LODS)。.rmmesh とエディターのキャッシュ (.rmlod) の 1 本の式。段が無ければ書かない。
void WriteLodChunk(Out& o, const MeshData& mesh) {
    if (mesh.lods.empty()) return;
    o.Chunk("LODS", [&] {
        o.Put<uint32_t>(static_cast<uint32_t>(mesh.lods.size()));
        o.Put(mesh.lodCull);
        for (const MeshLod& l : mesh.lods) {
            o.Put(l.screenSize);
            o.Put<uint32_t>(static_cast<uint32_t>(l.indices.size()));
            for (const uint32_t i : l.indices) o.Put(i);
            o.Put<uint32_t>(static_cast<uint32_t>(l.parts.size()));
            for (const MeshPart& p : l.parts) {
                o.Put(p.firstIndex);
                o.Put(p.indexCount);
                o.Put<int32_t>(p.material);
            }
        }
    });
}
bool ReadLodChunk(In& c, MeshData& m) {
    uint32_t n = 0;
    bool ok = c.Count(n, 4 + 4 + 4) && n <= static_cast<uint32_t>(kMaxLods) && c.Get(m.lodCull);
    m.lods.resize(ok ? n : 0);
    for (MeshLod& l : m.lods) {
        uint32_t count = 0;
        ok = ok && c.Get(l.screenSize) && c.Count(count, 4);
        l.indices.resize(ok ? count : 0);
        for (uint32_t& i : l.indices) ok = ok && c.Get(i);
        ok = ok && c.Count(count, 12);
        l.parts.resize(ok ? count : 0);
        for (MeshPart& p : l.parts) {
            int32_t mat = -1;
            ok = ok && c.Get(p.firstIndex) && c.Get(p.indexCount) && c.Get(mat);
            p.material = mat;
        }
    }
    return ok;
}

// クリップのチャンク (ANIM EVNT MANI CPAK ROOT)。.rmmesh と .rmclip の 1 本の式。
void WriteClipChunks(Out& o, const std::vector<Clip>& clips) {
    if (clips.empty()) return;
    o.Chunk("ANIM", [&] {
        o.Put<uint32_t>(static_cast<uint32_t>(clips.size()));
        for (const Clip& clip : clips) {
            o.Str(clip.name);
            o.Put(clip.duration);
            o.Put(clip.rate);
            o.Put(clip.frames);
            o.Put<uint32_t>(static_cast<uint32_t>(clip.tracks.size()));
            for (const BoneTrack& t : clip.tracks) {
                o.Str(t.bone);
                o.Put<uint32_t>(static_cast<uint32_t>(t.t.size()));
                for (const Vec3& v : t.t) o.V3(v);
                o.Put<uint32_t>(static_cast<uint32_t>(t.r.size()));
                for (const Quat& q : t.r) o.Q(q);
                o.Put<uint32_t>(static_cast<uint32_t>(t.s.size()));
                for (const Vec3& v : t.s) o.V3(v);
            }
        }
    });
    if (std::any_of(clips.begin(), clips.end(), [](const Clip& c) { return !c.events.empty(); })) {
        o.Chunk("EVNT", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(clips.size()));
            for (const Clip& clip : clips) {
                o.Put<uint32_t>(static_cast<uint32_t>(clip.events.size()));
                for (const ClipEvent& ev : clip.events) {
                    o.Put(ev.time);
                    o.Str(ev.name);
                    o.Put(ev.number);
                    o.Str(ev.text);
                }
            }
        });
    }
    if (std::any_of(clips.begin(), clips.end(), [](const Clip& c) { return !c.morphs.empty(); })) {
        o.Chunk("MANI", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(clips.size()));
            for (const Clip& clip : clips) {
                o.Put<uint32_t>(static_cast<uint32_t>(clip.morphs.size()));
                for (const MorphTrack& t : clip.morphs) {
                    o.Str(t.target);
                    o.Put<uint32_t>(static_cast<uint32_t>(t.weights.size()));
                    for (const float w : t.weights) o.Put(w);
                }
            }
        });
    }
    // 圧縮したクリップの動き (ClipPack.h。ANIM の後。圧縮していないクリップは 0)。
    if (std::any_of(clips.begin(), clips.end(), [](const Clip& c) { return !c.packed.empty(); })) {
        auto channel = [&](const PackedChannel& ch) {
            o.Put<uint8_t>(static_cast<uint8_t>(ch.kind));
            switch (ch.kind) {
                case PackedChannel::Kind::Empty: break;
                case PackedChannel::Kind::Constant:
                    for (const float v : ch.constant) o.Put(v);
                    break;
                case PackedChannel::Kind::Keys16:
                case PackedChannel::Kind::KeysFloat:
                    o.Put<uint32_t>(static_cast<uint32_t>(ch.keys.size()));
                    for (const uint16_t k : ch.keys) o.Put(k);
                    if (ch.kind == PackedChannel::Kind::Keys16) {
                        o.V3(ch.lo);
                        o.V3(ch.step);
                        for (const uint16_t q : ch.q) o.Put(q);
                    } else {
                        for (const float f : ch.f) o.Put(f);
                    }
                    break;
            }
        };
        o.Chunk("CPAK", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(clips.size()));
            for (const Clip& clip : clips) {
                o.Put<uint32_t>(static_cast<uint32_t>(clip.packed.size()));
                for (const PackedTrack& p : clip.packed) {
                    channel(p.t);
                    channel(p.r);
                    channel(p.s);
                }
            }
        });
    }
    if (std::any_of(clips.begin(), clips.end(), [](const Clip& c) { return c.root.enabled; })) {
        o.Chunk("ROOT", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(clips.size()));
            for (const Clip& clip : clips) {
                o.Put<uint8_t>(clip.root.enabled ? 1 : 0);
                o.Str(clip.root.bone);
                o.Put<uint8_t>(clip.root.horizontal ? 1 : 0);
                o.Put<uint8_t>(clip.root.vertical ? 1 : 0);
                o.Put<uint8_t>(clip.root.turn ? 1 : 0);
            }
        });
    }
}

// クリップのチャンク 1 つを `clips` に (.rmmesh と .rmclip の 1 本の式)。壊れている: false。
bool ReadClipChunk(std::string_view tag, In& c, std::vector<Clip>& clips) {
    bool ok = true;
    uint32_t n = 0;
    if (tag == "ANIM") {
        ok = c.Count(n, 4 + 12 + 4);
        clips.resize(ok ? n : 0);
        for (Clip& clip : clips) {
            uint32_t tracks = 0;
            ok = ok && c.Str(clip.name) && c.Get(clip.duration) && c.Get(clip.rate) && c.Get(clip.frames) && c.Count(tracks, 4 + 12);
            ok = ok && clip.frames >= 1 && clip.rate > 0 && clip.rate <= kMaxClipRate && clip.duration >= 0;
            clip.tracks.resize(ok ? tracks : 0);
            for (BoneTrack& t : clip.tracks) {
                // 各列の数は 0・1・frames のどれか。
                auto count = [&](uint32_t& k, size_t each) { return c.Count(k, each) && (k <= 1 || k == clip.frames); };
                uint32_t k = 0;
                ok = ok && c.Str(t.bone) && count(k, 12);
                t.t.resize(ok ? k : 0);
                for (Vec3& v : t.t) ok = ok && c.V3(v);
                ok = ok && count(k, 16);
                t.r.resize(ok ? k : 0);
                for (Quat& q : t.r) ok = ok && c.Q(q);
                ok = ok && count(k, 12);
                t.s.resize(ok ? k : 0);
                for (Vec3& v : t.s) ok = ok && c.V3(v);
            }
        }
    } else if (tag == "EVNT") {
        // (ANIM の後に書く。クリップの数が合わなければ壊れている)
        ok = c.Count(n, 4) && n == clips.size();
        for (size_t k = 0; ok && k < n; ++k) {
            uint32_t events = 0;
            ok = c.Count(events, 4 + 4 + 4 + 4);
            clips[k].events.resize(ok ? events : 0);
            for (ClipEvent& ev : clips[k].events) ok = ok && c.Get(ev.time) && c.Str(ev.name) && c.Get(ev.number) && c.Str(ev.text);
        }
    } else if (tag == "MANI") {
        // (ANIM の後に書く。クリップの数が合わなければ壊れている)
        ok = c.Count(n, 4) && n == clips.size();
        for (size_t k = 0; ok && k < n; ++k) {
            uint32_t tracks = 0;
            ok = c.Count(tracks, 4 + 4);
            clips[k].morphs.resize(ok ? tracks : 0);
            for (MorphTrack& t : clips[k].morphs) {
                uint32_t count = 0;
                ok = ok && c.Str(t.target) && c.Count(count, 4) && (count <= 1 || count == clips[k].frames);
                t.weights.resize(ok ? count : 0);
                for (float& w : t.weights) ok = ok && c.Get(w);
            }
        }
    } else if (tag == "CPAK") {
        // (ANIM の後に書く。クリップの数・骨の動きの数が合わなければ壊れている。鍵は PackedChannelValid で確かめる)
        ok = c.Count(n, 4) && n == clips.size();
        for (size_t k = 0; ok && k < n; ++k) {
            Clip& clip = clips[k];
            uint32_t tracks = 0;
            ok = c.Count(tracks, 3) && (tracks == 0 || tracks == clip.tracks.size());
            clip.packed.resize(ok ? tracks : 0);
            auto channel = [&](PackedChannel& ch, bool rotation) {
                uint8_t kind = 0;
                if (!c.Get(kind) || kind > static_cast<uint8_t>(PackedChannel::Kind::KeysFloat)) return false;
                ch.kind = static_cast<PackedChannel::Kind>(kind);
                if (ch.kind == PackedChannel::Kind::Constant) {
                    for (float& v : ch.constant) {
                        if (!c.Get(v)) return false;
                    }
                } else if (ch.kind != PackedChannel::Kind::Empty) {
                    uint32_t keys = 0;
                    if (!c.Count(keys, 2)) return false;
                    ch.keys.resize(keys);
                    for (uint16_t& key : ch.keys) {
                        if (!c.Get(key)) return false;
                    }
                    if (ch.kind == PackedChannel::Kind::Keys16) {
                        if (!c.V3(ch.lo) || !c.V3(ch.step)) return false;
                        uint32_t count = keys * 3;
                        if (static_cast<uint64_t>(count) * 2 > c.Rest().size()) return false;
                        ch.q.resize(count);
                        for (uint16_t& q : ch.q) {
                            if (!c.Get(q)) return false;
                        }
                    } else {
                        const uint64_t count = uint64_t{keys} * (rotation ? 4 : 3);
                        if (count * 4 > c.Rest().size()) return false;
                        ch.f.resize(static_cast<size_t>(count));
                        for (float& f : ch.f) {
                            if (!c.Get(f)) return false;
                        }
                    }
                }
                return PackedChannelValid(ch, clip.frames, rotation);
            };
            for (PackedTrack& p : clip.packed) ok = ok && channel(p.t, false) && channel(p.r, true) && channel(p.s, false);
            // (圧縮したクリップの tracks は骨の名前だけ)
            for (const BoneTrack& t : clip.tracks) ok = ok && (tracks == 0 || (t.t.empty() && t.r.empty() && t.s.empty()));
        }
    } else if (tag == "ROOT") {
        // (ANIM の後に書く。クリップの数が合わなければ壊れている)
        ok = c.Count(n, 1 + 4 + 3) && n == clips.size();
        for (size_t k = 0; ok && k < n; ++k) {
            ClipRootMotion& r = clips[k].root;
            uint8_t enabled = 0, horizontal = 0, vertical = 0, turn = 0;
            ok = c.Get(enabled) && c.Str(r.bone) && c.Get(horizontal) && c.Get(vertical) && c.Get(turn);
            r.enabled = enabled != 0;
            r.horizontal = horizontal != 0;
            r.vertical = vertical != 0;
            r.turn = turn != 0;
        }
    }
    return ok;
}

}  // namespace

std::string WriteBakedMesh(const MeshData& mesh, const std::vector<BakedPictures>& pictures) {
    Out o;
    o.bytes.assign(kMagic, kMagic + 8);
    o.Put<uint32_t>(kBakedMeshFormat);
    o.Chunk("BNDS", [&] {
        for (const float v : {mesh.min.x, mesh.min.y, mesh.min.z, mesh.max.x, mesh.max.y, mesh.max.z}) o.Put(v);
    });
    o.Chunk("VERT", [&] {
        o.Put<uint32_t>(static_cast<uint32_t>(mesh.vertices.size()));
        for (const MeshVertex& v : mesh.vertices) {
            for (const float f : {v.position.x, v.position.y, v.position.z, v.normal.x, v.normal.y, v.normal.z, v.uv.x, v.uv.y}) o.Put(f);
        }
    });
    o.Chunk("INDX", [&] {
        o.Put<uint32_t>(static_cast<uint32_t>(mesh.indices.size()));
        for (const uint32_t i : mesh.indices) o.Put(i);
    });
    o.Chunk("PART", [&] {
        o.Put<uint32_t>(static_cast<uint32_t>(mesh.parts.size()));
        for (const MeshPart& p : mesh.parts) {
            o.Put(p.firstIndex);
            o.Put(p.indexCount);
            o.Put<int32_t>(p.material);
        }
    });
    o.Chunk("MATL", [&] {
        o.Put<uint32_t>(static_cast<uint32_t>(mesh.materials.size()));
        for (size_t i = 0; i < mesh.materials.size(); ++i) {
            const MeshMaterial& m = mesh.materials[i];
            o.Str(m.name);
            o.Color4(m.baseColor);
            o.Put<uint8_t>(static_cast<uint8_t>(m.alpha));
            o.Put(m.alphaCutoff);
            o.Put(m.metallic);
            o.Put(m.roughness);
            o.Put(m.normalScale);
            o.Color4(m.emissive);
            for (size_t s = 0; s < 4; ++s) o.Str(i < pictures.size() ? pictures[i].path[s] : std::string());
        }
    });
    o.Chunk("SHRP", [&] {
        o.Put<uint32_t>(static_cast<uint32_t>(mesh.materials.size()));
        for (size_t i = 0; i < mesh.materials.size(); ++i) {
            for (size_t s = 0; s < 4; ++s) o.Put<uint8_t>(i < pictures.size() ? PackSampling(pictures[i].sampling[s]) : 0);
        }
    });
    if (std::any_of(mesh.materials.begin(), mesh.materials.end(), [](const MeshMaterial& m) { return m.toon.on; })) {
        o.Chunk("TOON", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(mesh.materials.size()));
            for (const MeshMaterial& m : mesh.materials) {
                const ToonLook& t = m.toon;
                o.Put<uint8_t>(t.on ? 1 : 0);
                if (!t.on) continue;
                o.Put<uint8_t>(t.autoShade ? 1 : 0);
                o.Color4(t.shade);
                o.Put(t.shadeDarkness);
                o.Color4(t.shadeTint);
                o.Put(t.edge);
                o.Put(t.feather);
                o.Put<uint8_t>(t.capLight ? 1 : 0);
                o.Put(t.ao);
                o.Color4(t.rim);
                for (const float f : {t.rimPower, t.rimLift, t.rimSoft, t.rimUsual, t.rimBack}) o.Put(f);
                o.Put<uint8_t>(t.rimInShadow ? 1 : 0);
                o.Put<uint8_t>(static_cast<uint8_t>(t.outline));
                o.Put(t.outlineWidth);
                o.Color4(t.outlineColor);
                o.Put(t.outlineLight);
            }
        });
    }
    if (mesh.skin) {
        const SkinData& skin = *mesh.skin;
        const size_t bones = skin.skeleton.bones.size();
        o.Chunk("SKEL", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(bones));
            for (const Bone& b : skin.skeleton.bones) {
                o.Str(b.name);
                o.Put<int32_t>(b.parent);
                o.V3(b.rest.t);
                o.Q(b.rest.r);
                o.V3(b.rest.s);
            }
        });
        o.Chunk("SKIN", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(skin.vertices.size()));
            for (const SkinVertex& v : skin.vertices) {
                for (const uint16_t b : v.bone) o.Put(b);
                for (const uint16_t w : v.weight) o.Put(w);
            }
        });
        o.Chunk("IBND", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(bones));
            for (size_t i = 0; i < bones; ++i) {
                const Mat4 m = i < skin.inverseBind.size() ? skin.inverseBind[i] : Mat4{};
                for (int c = 0; c < 4; ++c) {
                    for (int r = 0; r < 4; ++r) o.Put(m.m[c][r]);
                }
            }
        });
        if (!skin.springs.empty() || !skin.springColliders.empty()) {
            o.Chunk("SPRG", [&] {
                o.Put<uint32_t>(static_cast<uint32_t>(skin.springs.size()));
                for (const SpringChainSetting& ch : skin.springs) {
                    o.Str(ch.name);
                    o.Put<uint8_t>(ch.below ? 1 : 0);
                    o.Put<uint32_t>(static_cast<uint32_t>(ch.joints.size()));
                    for (const SpringJointSetting& j : ch.joints) {
                        o.Str(j.bone);
                        o.Put(j.stiffness);
                        o.Put(j.drag);
                        o.Put(j.gravity);
                        o.Put(j.radius);
                        o.V3(j.gravityDir);
                    }
                }
                o.Put<uint32_t>(static_cast<uint32_t>(skin.springColliders.size()));
                for (const SpringColliderSetting& c : skin.springColliders) {
                    o.Str(c.bone);
                    o.V3(c.offset);
                    o.Put(c.radius);
                }
            });
        }
        o.Chunk("BBOX", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(bones));
            for (size_t i = 0; i < bones; ++i) {
                o.V3(i < skin.boundsMin.size() ? skin.boundsMin[i] : Vec3{1e30f, 1e30f, 1e30f});
                o.V3(i < skin.boundsMax.size() ? skin.boundsMax[i] : Vec3{-1e30f, -1e30f, -1e30f});
            }
        });
    }
    WriteClipChunks(o, mesh.clips);
    // 別のファイル (.rmclip) に焼いたクリップ: 名前とゲームの中のパス (段階 7。ゲームは LoadClipFiles で読む)。
    if (!mesh.clipFiles.empty()) {
        o.Chunk("CLPF", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(mesh.clipFiles.size()));
            for (const BakedClipFile& f : mesh.clipFiles) {
                o.Str(f.name);
                o.Str(f.path);
            }
        });
    }
    if (!mesh.morphs.empty()) {
        o.Chunk("MRPH", [&] {
            o.Put<uint32_t>(static_cast<uint32_t>(mesh.morphs.size()));
            for (size_t k = 0; k < mesh.morphs.size(); ++k) {
                const MorphTarget& m = mesh.morphs[k];
                o.Str(m.name);
                o.Put(k < mesh.morphDefaults.size() ? mesh.morphDefaults[k] : 0.f);
                const size_t n = std::min(m.vertices.size(), m.position.size());
                o.Put<uint32_t>(static_cast<uint32_t>(n));
                for (size_t i = 0; i < n; ++i) {
                    o.Put(m.vertices[i]);
                    o.V3(m.position[i]);
                }
                const bool normals = m.normal.size() >= n && n > 0;
                o.Put<uint8_t>(normals ? 1 : 0);
                if (normals) {
                    for (size_t i = 0; i < n; ++i) o.V3(m.normal[i]);
                }
            }
        });
    }
    WriteLodChunk(o, mesh);
    return o.bytes;
}

std::optional<MeshData> ReadBakedMesh(std::string_view bytes, std::string* error, std::vector<TextureSampling>* samplingOfImage) {
    auto fail = [&](std::string msg) -> std::optional<MeshData> {
        if (error) *error = std::move(msg);
        return std::nullopt;
    };
    if (bytes.size() < 12 || std::memcmp(bytes.data(), kMagic, 8) != 0) return fail("焼いたモデルではありません");
    In in(bytes.substr(8));
    uint32_t format = 0;
    in.Get(format);
    if (format > kBakedMeshFormat) return fail(std::format("新しい版で焼いたモデルです (形式 {} / この版は {} まで)", format, kBakedMeshFormat));
    MeshData m;
    std::vector<std::array<uint8_t, 4>> sharp;  // マテリアルごと (SHRP)
    // 骨 (SKEL SKIN IBND BBOX): 全部読んでから確かめて、MeshData::skin にする。
    std::optional<Skeleton> skel;
    std::optional<std::vector<SkinVertex>> skinVertices;
    std::optional<std::vector<Mat4>> inverseBind;
    std::vector<SpringChainSetting> springs;
    std::vector<SpringColliderSetting> springColliders;
    std::vector<Vec3> boundsMin, boundsMax;
    std::string_view rest = in.Rest();
    for (;;) {
        std::string_view tag, body;
        const ChunkStep step = NextChunk(rest, tag, body);
        if (step == ChunkStep::End) break;
        if (step == ChunkStep::Broken) return fail("焼いたモデルが壊れています (途中で切れています)");
        In c(body);
        bool ok = true;
        uint32_t n = 0;
        if (tag == "BNDS") {
            ok = c.Get(m.min.x) && c.Get(m.min.y) && c.Get(m.min.z) && c.Get(m.max.x) && c.Get(m.max.y) && c.Get(m.max.z);
        } else if (tag == "VERT") {
            ok = c.Count(n, 32);
            m.vertices.resize(ok ? n : 0);
            for (MeshVertex& v : m.vertices) {
                ok = ok && c.Get(v.position.x) && c.Get(v.position.y) && c.Get(v.position.z) && c.Get(v.normal.x) && c.Get(v.normal.y) &&
                     c.Get(v.normal.z) && c.Get(v.uv.x) && c.Get(v.uv.y);
            }
        } else if (tag == "INDX") {
            ok = c.Count(n, 4);
            m.indices.resize(ok ? n : 0);
            for (uint32_t& i : m.indices) ok = ok && c.Get(i);
        } else if (tag == "PART") {
            ok = c.Count(n, 12);
            m.parts.resize(ok ? n : 0);
            for (MeshPart& p : m.parts) {
                int32_t mat = -1;
                ok = ok && c.Get(p.firstIndex) && c.Get(p.indexCount) && c.Get(mat);
                p.material = mat;
            }
        } else if (tag == "MATL") {
            ok = c.Count(n, 4);
            m.materials.resize(ok ? n : 0);
            for (MeshMaterial& mat : m.materials) {
                uint8_t alpha = 0;
                ok = ok && c.Str(mat.name) && c.Color4(mat.baseColor) && c.Get(alpha) && c.Get(mat.alphaCutoff) && c.Get(mat.metallic) &&
                     c.Get(mat.roughness) && c.Get(mat.normalScale) && c.Color4(mat.emissive);
                mat.alpha = alpha <= static_cast<uint8_t>(AlphaMode::Blend) ? static_cast<AlphaMode>(alpha) : AlphaMode::Opaque;
                int* slots[4] = {&mat.image, &mat.metallicRoughnessImage, &mat.normalImage, &mat.emissiveImage};
                for (int* slot : slots) {
                    std::string path;
                    ok = ok && c.Str(path);
                    *slot = -1;
                    if (!ok || path.empty()) continue;
                    // パスごとに画像 1 つ。
                    int found = -1;
                    for (size_t i = 0; i < m.images.size(); ++i) {
                        if (m.images[i].file == path) found = static_cast<int>(i);
                    }
                    if (found < 0) {
                        found = static_cast<int>(m.images.size());
                        m.images.push_back({path, {}, path});
                    }
                    *slot = found;
                }
            }
        } else if (tag == "TOON") {  // (MATL の後。数が合わない: 飛ばす)
            ok = c.Count(n, 1);
            if (ok && n == m.materials.size()) {
                for (MeshMaterial& mat : m.materials) {
                    ToonLook& t = mat.toon;
                    uint8_t on = 0, autoShade = 0, capLight = 0, inShadow = 0, outline = 0;
                    ok = ok && c.Get(on);
                    if (!ok || !on) continue;
                    t.on = true;
                    ok = ok && c.Get(autoShade) && c.Color4(t.shade) && c.Get(t.shadeDarkness) && c.Color4(t.shadeTint) && c.Get(t.edge) &&
                         c.Get(t.feather) && c.Get(capLight) && c.Get(t.ao) && c.Color4(t.rim) && c.Get(t.rimPower) && c.Get(t.rimLift) &&
                         c.Get(t.rimSoft) && c.Get(t.rimUsual) && c.Get(t.rimBack) && c.Get(inShadow) && c.Get(outline) && c.Get(t.outlineWidth) &&
                         c.Color4(t.outlineColor) && c.Get(t.outlineLight);
                    t.autoShade = autoShade != 0;
                    t.capLight = capLight != 0;
                    t.rimInShadow = inShadow != 0;
                    t.outline = outline <= static_cast<uint8_t>(ToonOutline::World) ? static_cast<ToonOutline>(outline) : ToonOutline::None;
                }
            }
        } else if (tag == "SHRP") {
            ok = c.Count(n, 4);
            sharp.resize(ok ? n : 0);
            for (auto& sm : sharp) {
                for (uint8_t& b : sm) ok = ok && c.Get(b);
            }
        } else if (tag == "SKEL") {
            ok = c.Count(n, 4 + 4 + 40) && n <= kMaxBones;
            skel.emplace();
            skel->bones.resize(ok ? n : 0);
            for (Bone& b : skel->bones) {
                int32_t parent = -1;
                ok = ok && c.Str(b.name) && c.Get(parent) && c.V3(b.rest.t) && c.Q(b.rest.r) && c.V3(b.rest.s);
                b.parent = parent;
            }
        } else if (tag == "SKIN") {
            ok = c.Count(n, 16);
            skinVertices.emplace(ok ? n : 0);
            for (SkinVertex& v : *skinVertices) {
                for (uint16_t& b : v.bone) ok = ok && c.Get(b);
                for (uint16_t& w : v.weight) ok = ok && c.Get(w);
            }
        } else if (tag == "IBND") {
            ok = c.Count(n, 64);
            inverseBind.emplace(ok ? n : 0);
            for (Mat4& mat : *inverseBind) {
                for (int col = 0; col < 4; ++col) {
                    for (int r = 0; r < 4; ++r) ok = ok && c.Get(mat.m[col][r]);
                }
            }
        } else if (tag == "BBOX") {
            ok = c.Count(n, 24);
            boundsMin.resize(ok ? n : 0);
            boundsMax.resize(ok ? n : 0);
            for (size_t i = 0; ok && i < n; ++i) ok = c.V3(boundsMin[i]) && c.V3(boundsMax[i]);
        } else if (tag == "SPRG") {
            ok = c.Count(n, 4 + 1 + 4);
            springs.resize(ok ? n : 0);
            for (SpringChainSetting& ch : springs) {
                uint8_t below = 0;
                uint32_t joints = 0;
                ok = ok && c.Str(ch.name) && c.Get(below) && c.Count(joints, 4 + 16 + 12);
                ch.below = below != 0;
                ch.joints.resize(ok ? joints : 0);
                for (SpringJointSetting& j : ch.joints) {
                    ok = ok && c.Str(j.bone) && c.Get(j.stiffness) && c.Get(j.drag) && c.Get(j.gravity) && c.Get(j.radius) && c.V3(j.gravityDir);
                }
            }
            uint32_t colliders = 0;
            ok = ok && c.Count(colliders, 4 + 12 + 4);
            springColliders.resize(ok ? colliders : 0);
            for (SpringColliderSetting& sc : springColliders) ok = ok && c.Str(sc.bone) && c.V3(sc.offset) && c.Get(sc.radius);
        } else if (tag == "MRPH") {
            ok = c.Count(n, 4 + 4 + 4 + 1);
            m.morphs.resize(ok ? n : 0);
            m.morphDefaults.assign(m.morphs.size(), 0.f);
            for (size_t k = 0; ok && k < m.morphs.size(); ++k) {
                MorphTarget& t = m.morphs[k];
                uint32_t count = 0;
                ok = c.Str(t.name) && c.Get(m.morphDefaults[k]) && c.Count(count, 16);
                t.vertices.resize(ok ? count : 0);
                t.position.resize(ok ? count : 0);
                for (size_t i = 0; ok && i < t.vertices.size(); ++i) ok = c.Get(t.vertices[i]) && c.V3(t.position[i]);
                uint8_t normals = 0;
                ok = ok && c.Get(normals);
                if (ok && normals) {
                    t.normal.resize(t.vertices.size());
                    for (Vec3& v : t.normal) ok = ok && c.V3(v);
                }
            }
        } else if (tag == "ANIM" || tag == "EVNT" || tag == "MANI" || tag == "CPAK" || tag == "ROOT") {
            ok = ReadClipChunk(tag, c, m.clips);
        } else if (tag == "LODS") {
            ok = ReadLodChunk(c, m);
        } else if (tag == "CLPF") {
            ok = c.Count(n, 4 + 4);
            m.clipFiles.resize(ok ? n : 0);
            for (BakedClipFile& f : m.clipFiles) ok = ok && c.Str(f.name) && c.Str(f.path) && !f.path.empty();
        }  // (このバージョンが知らないタグ: 飛ばす)
        if (!ok) return fail(std::format("焼いたモデルの {} が壊れています", std::string(tag)));
    }
    if (m.parts.empty() && !m.indices.empty()) m.parts.push_back({0, static_cast<uint32_t>(m.indices.size()), -1});
    std::string why;
    if (!IndicesInRange(m, &why)) return fail("焼いたモデルが壊れています: " + why);
    for (const MorphTarget& t : m.morphs) {
        for (size_t i = 0; i < t.vertices.size(); ++i) {
            if (t.vertices[i] >= m.vertices.size() || (i > 0 && t.vertices[i] <= t.vertices[i - 1])) {
                return fail("焼いたモデルのブレンドシェイプが壊れています (頂点の番号)");
            }
        }
    }
    for (const MeshPart& p : m.parts) {
        if (static_cast<uint64_t>(p.firstIndex) + p.indexCount > m.indices.size() || p.material >= static_cast<int>(m.materials.size())) {
            return fail("焼いたモデルの部分が壊れています");
        }
    }
    if (!LodsValid(m)) return fail("焼いたモデルの LOD の段が壊れています");
    if (skel || skinVertices || inverseBind) {
        if (!skel || !skinVertices || !inverseBind) return fail("焼いたモデルの骨が壊れています (SKEL / SKIN / IBND のどれかがありません)");
        const size_t bones = skel->bones.size();
        if (!ParentsFirst(*skel) || inverseBind->size() != bones || skinVertices->size() != m.vertices.size()) {
            return fail("焼いたモデルの骨が壊れています (親の番号か、数が合いません)");
        }
        for (const SkinVertex& v : *skinVertices) {
            for (size_t k = 0; k < 4; ++k) {
                if (v.weight[k] > 0 && v.bone[k] >= bones) return fail("焼いたモデルの骨が壊れています (頂点が無い骨を指しています)");
            }
        }
        SkinData skin;
        skin.skeleton = std::move(*skel);
        skin.vertices = std::move(*skinVertices);
        skin.inverseBind = std::move(*inverseBind);
        if (boundsMin.size() == bones) {
            skin.boundsMin = std::move(boundsMin);
            skin.boundsMax = std::move(boundsMax);
        } else {
            std::vector<Vec3> positions(m.vertices.size());
            for (size_t i = 0; i < positions.size(); ++i) positions[i] = m.vertices[i].position;
            ComputeBoneBounds(skin, positions);
        }
        skin.springs = std::move(springs);
        skin.springColliders = std::move(springColliders);
        m.skin = std::move(skin);
    }
    if (samplingOfImage) {
        samplingOfImage->assign(m.images.size(), TextureSampling{});
        for (size_t i = 0; i < m.materials.size() && i < sharp.size(); ++i) {
            const MeshMaterial& mat = m.materials[i];
            const int slots[4] = {mat.image, mat.metallicRoughnessImage, mat.normalImage, mat.emissiveImage};
            for (size_t s = 0; s < 4; ++s) {
                if (slots[s] >= 0 && sharp[i][s]) (*samplingOfImage)[static_cast<size_t>(slots[s])] = UnpackSampling(sharp[i][s]);
            }
        }
    }
    return m;
}

std::string WriteBakedClip(const Clip& clip) {
    Out o;
    o.bytes.assign(kClipMagic, kClipMagic + 8);
    o.Put<uint32_t>(kBakedClipFormat);
    WriteClipChunks(o, std::vector<Clip>{clip});
    return o.bytes;
}

std::optional<Clip> ReadBakedClip(std::string_view bytes, std::string* error) {
    auto fail = [&](std::string why) -> std::optional<Clip> {
        if (error) *error = std::move(why);
        return std::nullopt;
    };
    if (bytes.size() < 12 || std::memcmp(bytes.data(), kClipMagic, 8) != 0) return fail("焼いたクリップではありません");
    uint32_t format = 0;
    std::memcpy(&format, bytes.data() + 8, 4);
    if (format == 0 || format > kBakedClipFormat) return fail(std::format("新しい版で焼いたクリップです (形式 {} / この版は {} まで)", format, kBakedClipFormat));
    std::vector<Clip> clips;
    std::string_view rest = bytes.substr(12);
    bool anim = false;
    for (;;) {
        std::string_view tag, body;
        const ChunkStep step = NextChunk(rest, tag, body);
        if (step == ChunkStep::End) break;
        if (step == ChunkStep::Broken) return fail("焼いたクリップが壊れています (途中で切れています)");
        In c(body);
        if (tag == "ANIM" || tag == "EVNT" || tag == "MANI" || tag == "CPAK" || tag == "ROOT") {
            if (tag != "ANIM" && !anim) return fail(std::format("焼いたクリップの {} が ANIM より前にあります", std::string(tag)));
            anim = anim || tag == "ANIM";
            if (!ReadClipChunk(tag, c, clips)) return fail(std::format("焼いたクリップの {} が壊れています", std::string(tag)));
        }  // (知らないタグ: 飛ばす)
    }
    if (clips.size() != 1) return fail("焼いたクリップが壊れています (クリップが 1 つではありません)");
    return std::move(clips.front());
}

std::vector<std::string> LoadClipFiles(MeshData& mesh, const std::function<std::optional<std::string>(std::string_view path)>& read) {
    std::vector<std::string> problems;
    for (const BakedClipFile& f : mesh.clipFiles) {
        const auto bytes = read ? read(f.path) : std::nullopt;
        if (!bytes) {
            problems.push_back(std::format("クリップ「{}」({}) がゲームに入っていません", f.name, f.path));
            continue;
        }
        std::string why;
        auto clip = ReadBakedClip(*bytes, &why);
        if (!clip) {
            problems.push_back(std::format("クリップ「{}」({}): {}", f.name, f.path, why));
            continue;
        }
        mesh.clips.push_back(std::move(*clip));
    }
    mesh.clipFiles.clear();
    return problems;
}

std::string WriteLodCache(const MeshData& mesh, uint64_t key) {
    Out o;
    o.bytes.assign(kLodMagic, kLodMagic + 8);
    o.Put<uint32_t>(kLodCacheFormat);
    o.Put(key);
    WriteLodChunk(o, mesh);
    return o.bytes;
}

bool ReadLodCache(std::string_view bytes, uint64_t key, MeshData& mesh) {
    if (bytes.size() < 20 || std::memcmp(bytes.data(), kLodMagic, 8) != 0) return false;
    In in(bytes.substr(8));
    uint32_t format = 0;
    uint64_t stored = 0;
    if (!in.Get(format) || format != kLodCacheFormat || !in.Get(stored) || stored != key) return false;
    MeshData got;
    std::string_view rest = in.Rest();
    std::string_view tag, body;
    const ChunkStep step = NextChunk(rest, tag, body);
    if (step == ChunkStep::Broken) return false;
    if (step == ChunkStep::Chunk && tag == "LODS") {
        In c(body);
        if (!ReadLodChunk(c, got)) return false;
    }
    // その形に合うか (LodsValid が見るのは頂点の数と部品: 形を写さずに、段だけを入れ替えて確かめる)。
    std::swap(mesh.lods, got.lods);
    if (!LodsValid(mesh)) {
        std::swap(mesh.lods, got.lods);
        return false;
    }
    mesh.lodCull = got.lodCull;
    return true;
}

}  // namespace rm::space3d
