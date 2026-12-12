# 大模型的切块（Tiling）与 LOD 简化实践

本文总结 osgVerse 在 RVT/IFC/DWG 等 BIM 数据以及一般三角网模型上做“切块 + LOD + 3D Tiles 导出”的经验，
目标是换到其他引擎/工具链（Cesium、自研渲染器、Unreal/Unity 插件）时也能直接照搬流程与参数。

分两种情况讨论：

1. **一般模型**：连续三角网，可能带大量纹理/材质，几何与贴图内存都可能成为瓶颈。
2. **BIM 模型**：构件（element）数量多、单体很小、大量互不相连的壳体，且每个构件必须保留身份与属性。

---

## 0. 结论速览

| 维度 | 一般模型（多纹理） | BIM 模型（小零件 + 属性） |
|---|---|---|
| 主要矛盾 | 贴图显存 / 带宽、UV 接缝 | 构件身份与属性、draw call 数量、远景三角形预算 |
| 切分粒度 | 按三角形数（3 万~12 万/瓦片） | 按三角形数（0.8 万~2 万/瓦片）**且**限制每瓦片构件数 |
| 跨面处理 | 直接裁开三角形，边界顶点共享 | 小构件整体吸附到一侧，只有大构件才裁开 |
| 最细级几何 | 原始网格 | 原始网格，**一个构件一个 primitive，绝不合并** |
| 粗级几何 | 合并 + 简化（按材质） | 先丢最小构件 → 再按材质合并 → 再简化 |
| 简化算法 | QEM / meshopt，锁 UV seam 与切面边界 | meshopt（带属性权重），锁切面边界 |
| 纹理 | 每瓦片 atlas + 逐级降分辨率 + KTX2 | 通常复用原贴图即可，注意不要内嵌重复 |
| 属性 | 无（或少量瓦片级属性） | batch table / EXT_structural_metadata，逐构件 |
| LOD 级数 | 3~5 级 | 2~4 级（构件本身太小，再粗只能靠丢件/合并） |

一句话：**几何上“切分保证无裂缝、粗级先筛后简”；属性上“只挂在最细级、随瓦片分区、按 id 回查”。**

---

## 1. 共同基础

### 1.1 预处理

- 烘焙世界变换（把节点矩阵压进顶点），输出统一为一种坐标约定（如 Z-up，米）。
- 顶点焊接（位置量化，例如 1e-4 m），去掉退化三角形、零面积面。
- 检查/重建法线；没有法线的模型在 PBR 渲染下会全黑。
- 统计每个对象的三角形数与包围盒，后续“吸附/丢件/预算”都依赖它。
- 记录对象身份（GUID、名称、类别、来源 id）与属性表，**不要等到切分后再找**。

### 1.2 切分

- 结构：四叉树（X/Y 交替，适合建筑/倾斜摄影）或八叉树（含 Z，适合设备/复杂机械）。
- 划分点：按三角形**质心**的中位数切，而不是按包围盒均分（避免一側空、一側爆）。
- 跨切面的三角形：用 Sutherland–Hodgman 真正裁开；切面上的新顶点通过“边缓存/顶点哈希”在相邻瓦片间共享，
  保证坐标逐位一致，后续不会出现 T 形裂缝。
- 停止条件：三角形数 ≤ `tri-per-tile`、或达到最大层数、或桶太小（`min-triangles-to-split`）。
- 顶层可以再加一层 N×M 网格（500~1000 m 一格），便于增量生成与按区域调度。

### 1.3 LOD 的切换依据

不要用“绝对米数”，用**屏幕投影误差**：

- OSG/`PagedLOD`：`PIXEL_SIZE_ON_SCREEN`，阈值取包围球在屏幕上的像素半径（如 512 px），每多一级阈值翻倍。
- 3D Tiles：`geometricError` + `REPLACE`。经验公式：
  - 叶子：`GE = 0.5 × 瓦片最大边长`
  - 父节点：`GE = 2 × max(子节点 GE)`
  - 也可按 `GE = 0.5 × 最大边长 × 系数` 微调（0.5 偏保守，0.3 更早切细）。
- 注意：**离群构件会把整棵树的包围盒放大**，导致父节点 GE 虚高、默认视角“什么都看不到”。生成后要检查
  GE 分布，必要时剔除离群构件或改用分位数包围盒。

### 1.4 降低面数的三种手段（不要混为一谈）

| 手段 | 作用 | 代价 | 适用 |
|---|---|---|---|
| A. 对象筛选（丢小件） | 直接减少对象数与三角形 | 远景缺少小构件 | BIM / 零件模型 |
| B. 几何简化（QEM/meshopt） | 保留外形、减少三角形 | 形状细节损失、UV/法线失真 | 连续网格 |
| C. 合并（同材质/StateSet） | 减少 draw call、更易简化 | 丢失逐对象身份与拾取 | 仅粗级 |

BIM 的粗级通常是 **A → C → B**（先筛、再并、再简），因为几千个断开的小壳体让纯 B 几乎无效；
一般模型的粗级是 **C → B**，因为对象本身很大、面数集中。

伪代码（适用于两种模型，只是参数不同）：

```text
build_coarse(tile, budget, is_bim):
    parts = tile.parts                       # 一般模型: 按材质分块；BIM: 一个构件一个 mesh
    if is_bim:
        parts = keep_largest(parts, budget*1.5)   # A: 按三角形数降序保留，丢最小件
    groups = group_by_material(parts)             # C: 按 StateSet/材质分组
    for g in groups:
        merge(g)
        target = budget * g.triangles / total
        simplify(g, target,
                 lock_border = not is_bim_proxy,
                 max_error = tile_diagonal * 0.01)
    return groups
```

- `lock_border`：叶子粗级必须锁（切面顶点是相邻瓦片的接缝）；内部节点的远视 proxy 可以不锁，换取更大压缩。
- `max_error`：一般取瓦片对角线 0.5%~2%；太小简化不掉，太大会破面。

---

## 2. 情况一：一般模型（可能带大量纹理）

### 2.1 流程

1. **预处理**：合并重复材质、删内部不可见面、焊接顶点、统一单位与坐标系、检查 UV。
2. **切分**：`tri-per-tile` 3 万~12 万；带大量大贴图时取小值，避免单瓦片纹理过多。
3. **纹理重打包（关键步骤）**：
   - 瓦片内把同材质/同 shader 的贴图合进一张 **atlas**（2~8 张合 1 张），减少 draw call 与请求数。
   - atlas 边缘留 4~8 px padding，并复制边缘像素，防止 mipmap 渗色。
   - 大贴图按瓦片拆分（一张 8K 贴图被多个瓦片共享时，允许复制到各瓦片，但要按 LOD 降分辨率）。
4. **逐级生成**：
   - LOD1 = 1/2 分辨率贴图 + 50% 三角形
   - LOD2 = 1/4 + 25%
   - LOD3 = 1/8 + 12.5%（贴图不低于 64×64，避免远景糊成纯色）
5. **压缩与传输**：不透明用 JPEG，带透明用 PNG/WebP；GPU 侧优先 **KTX2/Basis**（省显存、可直接上传）；
   几何可选 `EXT_meshopt_compression` / Draco。
6. **校验**：纹理接缝、法线贴图强度、远处颜色是否走样、单瓦片体积与显存估算。

### 2.2 纹理预算

- 单瓦片贴图总像素建议 ≤ 2048×2048×4（约 16 MB 未压缩）。
- 一张 atlas 建议 2048 或 4096，不宜更大（移动端 2048 封顶）。
- 不要把整张贴图**内嵌**到每个 b3dm/glb：要么按瓦片裁切，要么放公共纹理库按 URI 引用。
  内嵌会导致瓦片体积重复膨胀，且浏览器/引擎无法共享显存。
- 法线/粗糙度贴图分辨率不要超过漫反射；远景 LOD 可以只留漫反射 + 顶点色。

### 2.3 简化的注意点

- 锁 **UV seam** 顶点与切面边界顶点，否则贴图会撕开。
- 使用带属性的简化（meshopt `simplifyWithAttributes`，UV/法线作为加权属性），比纯位置 QEM 更保形。
- 硬边（法线断裂）处要么锁边，要么允许简化但重新计算平滑组。
- 远景可以去掉法线贴图、用更低的几何，但**不要改变 UV 布局**，否则 atlas 失效。

### 2.4 参数建议

| 参数 | 推荐值 | 说明 |
|---|---|---|
| tri-per-tile | 30k~120k | 纹理多时取小 |
| max-level | 6~10 | 与模型范围相关 |
| LOD 级数 | 3~5 | 每级 0.5 比例 |
| 简化误差 | 对角线 0.5%~1% | 缝合/硬边多时取小 |
| 贴图上限/瓦片 | 2048² | atlas 4096² 需评估显存 |
| 单 b3dm | < 2~4 MB | 超了优先降贴图而不是降几何 |

### 2.5 常见问题

- **贴图跨瓦片重复**：显存翻倍。解决：按瓦片裁切 + 逐级降分辨率，或公共纹理库 + 引用。
- **atlas 渗色**：padding 不足或 mipmap 生成时未做边缘扩展。
- **远景“糊成一块”**：贴图降到 64² 以下或 LOD 级数太粗；保留最低一级的漫反射即可。
- **单瓦片过大**：先看是几何还是贴图占主导（b3dm 里 GLB 的 image 占比），分别处理。

---

## 3. 情况二：BIM 模型（小零件繁多、属性丰富）

### 3.1 关键约束

1. **身份不能丢**：每个构件（element）必须能回答“我是谁、属于哪一层、什么类型、GUID 是什么”。
2. **属性必须能回查**：在查看器里点选任意构件，都要能拿到完整 property sets。
3. **小构件不能被切碎**：一个门/阀门被切成两半会出现两条记录、属性重复、统计错误。
4. **构件之间没有共享边**：meshopt/QEM 对“几千个独立壳体”几乎不起作用，简化收益很低。

### 3.2 流程

1. **读取阶段保留属性**
   - 属性通常在元素 Group 上，不在 Geometry 上；必须显式下推到每个 Drawable，否则切分后丢失。
   - 每个构件建议保留：`guid`、`name`、`kind/category`、`typeName`、`level`、`sourceClass`、
     `nativeTypeId`、`sourceId`、`material`（可能为空）+ 全部 property sets。
   - 属性统一序列化成一段 JSON（`MetadataJSON`）挂在几何对象上，切分工具不必依赖 BIM 库。
2. **切分前决定“吸附”规则**
   - 小对象（三角形 ≤ N **或** 包围盒对角线 ≤ S）整体归入切面某一侧，不切开。
   - 典型值：`N = 64~256`，`S = 0.5~1.0 m`（按模型尺度调整）。
   - 大对象（墙、楼板、屋面板）允许跨瓦片裁切；裁切后同一个 GUID 会在多个瓦片各有一份副本，
     属性重复但不丢失——统计时要按 GUID 去重。
3. **切分参数**
   - `tri-per-tile` 0.8 万~2 万；同时限制每瓦片构件数（如 ≤ 2000），否则 batch table 与 draw call 会失控。
   - 层数 6~10；顶层网格 500~1000 m 便于增量。
4. **最细级（LOD0）**
   - 一个构件一个 primitive/drawable，**不合并**（合并后无法按对象拾取，也无法按属性过滤）。
   - 保留原始三角形，不做简化（除非单瓦片超大，此时优先继续细分而不是简化）。
5. **粗级（LOD1..n）**
   - 叶子粗级：保留对象分离（便于拾取与高亮），但可以先丢小件再逐构件简化。
   - 内部节点：写一个“远视 proxy”——按对象三角形数降序保留到预算 → 按材质/StateSet 合并 →
     简化到预算（例如 5000~20000 三角形，单 batch 条目）。
   - 比例：每级 0.5；误差：对角线 1%~2%；叶子锁边界，proxy 不锁。
   - 远视 proxy 的属性条目应标成空对象或 `{"proxy":true}`，读取端显示“远景代理”而不是空属性。
6. **LOD 级数**
   - 2~4 级即可。构件本身只有几十~几千三角形，纯简化在第 2 级之后基本无效，继续降级只能靠丢件，
     会导致远景“缺构件”，需要产品侧确认可接受。
7. **属性随瓦片分区**
   - 每个瓦片只保存本瓦片构件的属性，**不要整模型复制**。
   - 相同属性集合可共享（例如同类型墙的属性完全一致时按模板复用）。
   - 属性扁平化：常用字段放顶层（便于筛选），完整 property sets 嵌在 `properties` 下。
   - 空值字段建议直接省略：否则查看器会显示“有 key 无值”的噪声（例如 RVT 的 `category`/`material`
     经常为空）。
8. **拾取链路**
   - 最细级：`BatchId`/`featureId` → batch table 条目 → 物化到对象 UserData。
   - 粗级 proxy：识别标记并提示“远景 LOD 代理，无逐构件属性，请放大”。
   - 读取端应提供“按 id 惰性补齐属性”的能力，避免一次性把所有属性读进内存。
9. **导出格式**
   - 3D Tiles 1.0：b3dm + batch table（`BATCH_LENGTH` + `"user_data": [{...}, ...]`），兼容性最好。
   - 3D Tiles 1.1：`glb` + `EXT_mesh_features`（feature id）+ `EXT_structural_metadata`（property table，
     列式、可二进制），适合属性量大、需要按列过滤的场景；b3dm/i3dm 已进入废弃流程。

### 3.3 粗级算法（可直接照搬）

```text
build_bim_coarse(tile, budget):
    parts = tile.parts                         # 一个构件一个 mesh
    # A. 保留大件（关键：BIM 的简化收益主要来自这里）
    sort parts by triangles desc
    keep = []
    kept_tris = 0
    for p in parts:
        if keep is empty or kept_tris + p.triangles <= budget * 1.5:
            keep.push(p); kept_tris += p.triangles
        else:
            free(p)                            # 直接释放，不进入粗级
    # C. 按材质合并（粗级不需要逐对象身份）
    groups = group_by_material(keep)
    total = sum(triangles(g) for g in groups)
    # B. 逐组简化到预算份额
    for g in groups:
        merge(g)
        target = max(4, budget * triangles(g) / total)
        simplify(g, target,
                 lock_border = false,          # proxy 不锁边界
                 max_error   = tile_diagonal * 0.02)
    return groups

build_bim_leaf_lod(tile, ratio=0.5):
    parts = tile.parts
    for level in 1..max_levels-1:
        target = total * ratio
        keep = largest_parts_within(target * 1.5)
        for p in keep:
            simplify(p, share_of(target), lock_border = true)   # 叶子必须锁
        if total < min_triangles: break
```

### 3.4 属性存储大小控制

- 单个 batch table 建议 < 1~2 MB；超了就把瓦片继续细分，或把属性拆成“常用字段 + 外部属性文件”。
- 每条构件属性只保留查看器真正需要的字段；property sets 全量保留时可以 gzip/brotli 压缩。
- 3D Tiles 1.1 的 property table 更适合大属性集：数值列二进制存储，字符串列可共享字典。
- 如果使用 1.0 batch table，务必让 `"user_data"` 数组长度与 `BATCH_LENGTH` 一致，否则部分引擎会整表丢弃。

### 3.5 参数建议与实测参考

| 参数 | 推荐值 | 说明 |
|---|---|---|
| tri-per-tile | 8k~20k | 同时限制构件数 ≤ 2000 |
| max-level | 6~10 | |
| 小构件吸附 | 三角形 ≤ 64~256 或 ≤ 0.5~1 m | 避免切碎 |
| LOD 级数 | 2~4 | |
| 每级比例 | 0.5 | |
| 叶子简化误差 | 对角线 1% | 必须锁边界 |
| 内部 proxy 预算 | 5k~20k 三角形 | 按模型大小 |
| proxy 误差 | 对角线 2% | 可不锁边界 |
| 单 b3dm | < 2 MB | 超了继续细分 |

一个实际的交付案例（Revit 基础竣工模型，35 251 三角形 / 1479 构件，9 个 b3dm）：

| 瓦片 | batch 数 | mesh 数 | 三角形 |
|---|---|---|---|
| 根节点（合并 proxy） | 1 | 1 | 10 000（预算命中） |
| 叶子粗级 | 129 | 129 | 6426 |
| 叶子最细级 | 406 | 406 | 8984 |

可以看到：根节点靠“合并 + 简化”压到预算；叶子粗级只降到 ~72%，**主要收益来自丢掉 68% 的小构件**，
纯几何简化对几十个三角形的小壳体几乎无效。

### 3.6 常见问题

- **属性丢失**：属性在 Group/元素上，切分只搬了几何。→ 读取时就下推到 Geometry。
- **同一构件出现多次**：被切面切开或跨瓦片重复。→ 小件吸附；大件按 GUID 去重统计。
- **粗级点选不到属性**：点到 proxy。→ 标记 proxy 并在 UI 提示放大；拾取时优先非 proxy 结果。
- **远景缺件**：粗级丢件策略太激进。→ 提高 `budget` 或按类别保留（如门窗优先保留）。
- **包围盒/GE 虚高**：少数离群构件把根 bbox 放大。→ 剔除离群件、或用分位数包围盒重算 GE。
- **属性表过大**：单瓦片属性 JSON 膨胀。→ 细分瓦片、只留必要字段、或改用 1.1 property table。
- **类别/材质恒为空**：不是查看器问题，是源格式没有该字段（如 RVT 的 `category`/`materialName`）。
  → 要么从属性里反查填充，要么省略空字段。

---

## 4. 决策表：什么时候用哪种手段

| 现象 | 首选手段 |
|---|---|
| 单瓦片三角形太多，但对象很大 | 继续细分（调小 tri-per-tile） |
| 单瓦片对象数太多、draw call 高 | 合并同材质（仅在粗级） |
| 远景三角形超预算 | 丢最小构件 → 合并 → 简化 |
| 简化后破面/接缝 | 降低误差、锁边界/UV seam、改用带属性简化 |
| 贴图显存高 | atlas + 逐级降分辨率 + KTX2 |
| 单瓦片文件大 | 先看是几何还是贴图；分别细分/降分辨率 |
| 构件身份必须保留 | 最细级禁止合并，属性随瓦片分区 |

---

## 5. 校验清单

**几何**

- [ ] 切分前后三角形数守恒（允许切面产生的少量新增顶点/三角形）。
- [ ] 相邻瓦片切面顶点坐标逐位一致（哈希比对），无明显裂缝。
- [ ] 简化后没有翻面/破洞（抽检近景与远景）。
- [ ] 包围盒与 `geometricError` 合理，默认视角可见模型。

**属性（BIM）**

- [ ] 每个构件在某一级有且只有一条属性记录；GUID 唯一（跨瓦片副本需按 GUID 去重）。
- [ ] 属性覆盖率 = 有属性的构件数 / 总构件数，应接近 100%（proxy 除外）。
- [ ] 空字段率统计（如 category/material 全空则考虑省略）。
- [ ] 点选任意可见构件都能拿到 guid/name/属性。

**体积与性能**

- [ ] 单瓦片 b3dm/glb < 2~4 MB，超限的瓦片有明确原因（大贴图/大构件）。
- [ ] 逐级文件大小递减合理，最粗级应显著小于最细级。
- [ ] 首屏加载瓦片数与请求数在预期内（避免一次拉全量）。
- [ ] 显存估算：贴图总量 × 1.33（mipmap）≤ 目标设备预算。

**端到端**

- [ ] `tileset.json` 可被目标引擎（Cesium / 自研）直接加载。
- [ ] 由远及近逐级替换无明显跳变。
- [ ] 拾取/高亮/属性面板在 1.0 与 1.1 两种格式下都正确。

---

## 6. 参数速查

| 参数 | 一般模型 | BIM 模型 |
|---|---|---|
| tri-per-tile | 30k~120k | 8k~20k（构件数 ≤ 2000） |
| 每瓦片构件数上限 | — | 2000 |
| 小件吸附阈值 | — | 三角形 ≤ 256 或尺寸 ≤ 1 m |
| LOD 级数 | 3~5 | 2~4 |
| 每级比例 | 0.5 | 0.5 |
| 简化误差 | 对角线 0.5%~1% | 叶子 1%，proxy 2% |
| 边界锁 | 切面 + UV seam | 叶子切面边界；proxy 不锁 |
| 粗级合并 | 按材质 | 按材质（内部 proxy） |
| 粗级丢件 | 一般不需要 | 必须（按三角形数） |
| 纹理 | atlas + 1/2^n 分辨率 + KTX2 | 复用原贴图，避免重复内嵌 |
| 单瓦片上限 | 2~4 MB | 2 MB |
| 属性 | 瓦片级少量 | batch table / property table，逐构件 |

---

## 7. 已知坑与处理

1. **`BATCH_LENGTH` 与 batch table 数组长度不一致** → 整表被丢弃，所有构件都没属性。
2. **`_BATCHID` 的数据类型**：float 很常见（很多导出器写 float），读取端要按 accessor 的 `componentType`
   解码，不能一律当整数读。
3. **叶子瓦片走了“只解析 GLB”的读取路径** → 绕过 batch table，只剩一个 batchId。读取实现要让 b3dm
   统一走带 batch table 的解析器。
4. **scene/node extras 被逐对象复制** → 根节点出现成百上千条重复描述，界面刷屏。extras 只应加到场景根一次。
5. **proxy 抢拾取**：LOD 调度器在精细内容未加载时可能命中内联 proxy，拾取逻辑要优先非 proxy 结果。
6. **属性 dump 进 Description** → 查看器介绍面板被整段 JSON 淹没；Description 只写 `name (guid)` 摘要。
7. **粗级 batch 条目写成 `{}`** → 查看器显示“无属性”；读取端要识别并提示“远景代理”。
8. **空字符串字段** → 出现“有 key 没值”的噪声；生成端省略，或查看器显示 `(empty)`。
9. **GLB 内嵌图片** → 每块瓦片重复携带同一张图；要么按瓦片裁切，要么外部引用。
10. **简化后接缝开裂** → 未锁切面/UV seam；或相邻瓦片使用了不同的简化误差。

---

## 8. 附：osgVerse 中的对应实现（供对照）

- 读取并保留属性：`plugins/osgdb_bim/ReaderWriterBIM.cpp`
  （`MetadataJSON` 默认写入每个元素几何；`NoMetadataJson` 可关闭）。
- 切分与 LOD：`readerwriter/OsgbTileCreator.cpp`
  - 切分：四叉树/八叉树 + 质心中位数 + 切面裁剪 + 边界顶点共享
  - 小件吸附：`maxObjectTrianglesToCut` / `maxObjectExtentToCut`
  - 叶子 LOD：`buildTileLods()`（先丢最小件，再逐构件 `simplifyPartToTarget(..., lockBorder=true)`）
  - 内部 proxy：`buildParentParts()`（按 `parentTriangleBudget` 保留大件 → 按 StateSet 合并 → 简化）
  - 简化：`meshopt_simplifyWithAttributes`，法线/UV/顶点色加权
- 3D Tiles 导出：`readerwriter/SaveScene3dtiles.cpp`
  - `geometricError`：叶子 = 最大边长 × `geometricErrorScale`（默认 0.5），父 = 2 × 子最大值，`REPLACE`
  - batch table：`BATCH_LENGTH` + `"user_data": [{...}, ...]`（每 Drawable 一条）
  - 可选导出期简化：`maxTrianglesPerContent` + `simplifyContentRatio`（默认关闭）
- 读取端属性回填：`readerwriter/Utilities.cpp`
  - 每个 tile 一份共享 `BatchTable`，构件只存 `BatchId`，按需物化到 UserData
- 常用命令（`tests/paging_lod_example.cpp`）：

```bash
# 读取 BIM（保留属性）→ 切块 → 直接导出 3D Tiles（batch table 一起写出）
osgVerse_Test_Paging_Lod create <model.rvt> <outDir> \
    --object-properties --bim-metadata --batch-table \
    --tri-per-tile 10000 --max-level 8 --lod-levels 4 --lod-ratio 0.5 \
    --lod-max-error 1.0 --min-lod-tris 64 --pixel 512 \
    --parent-tris 10000 --object-snap-tris 256 --object-snap-size 1.0 --no-view

# 已有 PagedLOD 金字塔时，单独导出为 3D Tiles
osgVerse_Test_Paging_Lod save3dtiles <root.osgb...> <tilesDir> --batch-table \
    --origin <lon> <lat> <height>

# 校验
osgVerse_Test_Paging_Lod verify <outDir> --no-border-check
osgVerse_Test_Paging_Lod verify-3dtiles <tileset.json>
osgVerse_Test_Paging_Lod b3dm-info <tile.b3dm> --read
```

> 这些参数名与本文第 6 节一一对应；换到其他工具链时，按第 6 节的语义映射到目标平台的参数即可。
