# M1 光照 — 交接/跨包 notes（task-13, m1-light）

## A. 本包改动的文件（均在 task-13 write scope 内）
* `osgverse/applications/tidewater_demo/shaderlib.inc` — Environment SH9 `twSkyAmbient` (+`twEnvSH9`)、`twCloudShadow` 参考公式、`twGroundBounce` view/selfShade、`sampleShadow` 参考 bias + 云影折入；新 uniform `twEnvSH[9]`、`twAmbModel`、`twShadowRefBias`、`twCloudInShadow`。
* `osgverse/applications/tidewater_demo/atmosphere.inc` — 晴空 SH9 烘焙（`Data::envSH[9]`）+ 日志 `envSHup=`。
* `osgverse/applications/tidewater_demo/shadow_map.inc` — `applyShadowUniforms()` 加 `twShadowRefBias`/`twCloudInShadow`。
* `osgverse/applications/tidewater_demo/tidewater_main.cpp` — 仅 applyCommonUniforms / twApplyAtmosphere 段：`twEnvSH` 上传、`twAmbModel`、`twNight` 修复 `smoothstepf(0.02f,0.18f,-dir.z())`。
* `osgverse/applications/tidewater_demo/tunables.inc` — `ambientModel`(TW_AMB)、`shadowRefBias`(TW_SBIAS)、`cloudInShadow`(TW_CLOUDSH)、`u_envSH`/`u_ambModel`。
* `osgverse/assets/shaders/tidewater/prop.frag` — bounce × albedo。
* 未改：post/beauty/bloom/meter/sky、ocean/fft_ocean、terrain/terrain.vert/textures、vegetation/canopy/palm/fern/grass、village.inc/wood.frag/village.frag、reef/fish/whale/boat/bird、props*.inc、assets、tools。

## B. 新 uniform / 语义（给写 shader 的 agent）
| uniform | 语义 |
|---|---|
| `twEnvSH[9]` | 晴空环境 SH9（irradiance/π，local z-up 基：Y0=0.282095, Y1=0.488603*z, Y2=x, Y3=y, Y4=1.092548*x*z, Y5=y*z, Y6=0.315392*(3z²−1), Y7=1.092548*x*y, Y8=0.546274*(x²−y²)）。默认不再需要直接读；用 `twSkyAmbient(N)`。 |
| `twAmbModel` | 1=SH9（默认），0=旧 `mix(horizonColor*0.25, skyIrradiance*(1+cc*K), Nz*0.5+0.5)` 回退（TW_AMB=0）。 |
| `twShadowRefBias` | 1=参考 bias/normalBias 全部级联（默认），0=旧 P18 c1/c2 bias（TW_SBIAS=0）。 |
| `twCloudInShadow` | 1=`sampleShadow()` 内含 `twCloudShadow`（默认），0=不含（TW_CLOUDSH=0）。 |
`twGroundBounce(N)`：返回 irradiance/π，**调用方必须 × albedo**（`albedo * twGroundBounce(N)`）；包含 view=(1−Nz)/2、selfShade、低日角截止；已含 twBounce 开关。
`twCloudShadow(wp)`：0.85 强度参考云影（1=无云影），用于 bounce 或不经 sampleShadow 的材质直射。
`sampleShadow(wp,N,ndl)`：CSM × 云影（× hill 未来）。**不要再对直射额外乘 `twCloudShadow`**（bounce 可以）。

## C. 已通知并在收尾时核对的他人文件问题
1. `village.frag:628` / `:669`（`vlgFallback`）：bounce 缺 `albedo *` —— **已由 m1-village-mat 修**，在 22:01:13 exe 生效（`albedo * twGroundBounce(N) * twCloudShadow(vWorld)`）。
2. `ocean.frag:503`：`sampleShadow(...) * twCloudShadow(vWorld)` 双重云影 —— **已由 m1-ocean2 修**，在 22:01:13 exe 生效（只留 `sampleShadow`，其内已含云影）。
3. `reef.frag`：21:29 之前 `mix(float,vec3,float)` 编译错误已由 m2-life 修；`reef.frag:423-424` 已注明不重复乘云影。boat/whale/fish/birds/crab/gull 直射云影由 m2-life 决定是否加 `twCloudShadow(vWorld)`。
4. `wood.frag` 已由 m1-village-mat 修 `albedo * bounce`；`village.frag` 主路径（`village.frag:177`）已正确 `bounce * diffuseColor`，只需修 fallback。
5. `palm/fern/grass/canopy/canopy_imp` 已由 m1-veg 去掉直射重复 `* cs`（与 `twCloudInShadow=1` 匹配）。
6. `main.cpp` 的 `[DBG] ...` 打印是 m1-veg 的，不是本包；收尾请 lead 决定删留。

## D. 没有做 / 留给后续（不阻塞 M1 收尾）
* heightfield 山影（TerrainGPU 512²/24 步）：未做；建议实现：CPU 烘 512² `(top, occ)` → 复用纹理单元 29（0–31 全占；spray/shore_sim 会覆盖但那些 shader 不用山影）→ shaderlib `twHillShadow(wp)`，`sampleShadow` 里 `s *= hill`（参考 `w=occ*0.012+0.35; mix(1,smoothstep(-w,w,P.z-top),baked)`）。`twTerrain::height` 已可用。
* GroundBounce 512² map / 高度 fade / 海面反弹：需要 P；现有调用点只传 N → 未做（见报告 §7.2）。
* alpha-cutout 阴影 caster / 树冠 proxy 挂 casters：未做（shadow_map.inc 深度 pass 仍无 alpha；m1-veg 已把 palm 移出 casters，canopy proxy 归 m1-veg）。
* 云影 256² 烘焙图：未做；当前 6-tap 逐片元（成本 ≈0，边缘粗）。

## E. A/B 开关与证据
* `TW_AMB=0`（旧环境光）、`TW_SBIAS=0`（旧远级联 bias）、`TW_CLOUDSH=0`（直射无云影）、`TW_BOUNCE=0`（无反弹）。
* 截图/compare：`tmp/m1/lighting/f-*.png`、`s3-*`、`s2n-*`、`s4-*`、`*-cmp.png`；参考 SH/云影探针 `ref-env.json` + `probe_env.mjs`。
* 最终 exe：22:01:13（MD5 `80402CAD35298218F012017D1DB9EC5D`）；最终截图 `tmp/m1/lighting/g-*.png`，A/B 对照 `g-beach-oldamb`、`g-village-nobounce`；21:57:44 的 `f-*`/`s*` 系列保留作过程证据。报告：`tmp/m1/lighting.md`。
