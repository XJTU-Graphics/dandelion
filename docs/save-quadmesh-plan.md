# 保存四边面 Mesh｜落点方案（B 分支出具，2026-12-12）

> 状态：**方案文档，本轮不实施代码**（任务书要求）。
> 读者：决策者（是否让 B 越界自己实现保存）、A、C。
> 相关文档：`docs/interface-quadmesh-B.md` 第 7 节（保存改造要求）。

---

## 0. 先纠正一处前提（重要，直接决定成本）

任务书背景写"M`esh` 没有任何持久化多边形拓扑的通道"。**这一条在当前仓库已不成立**：

- `Mesh::polygons` 早已存在并投入使用：`src/geometry/mesh.hpp:63`
  ```cpp
  std::vector<std::vector<unsigned int>> polygons;   // 逻辑面顶点环，唯一真源
  ```
- 它由导入侧写入（`src/scene/group.cpp:133`），由半边网格同步写入（`src/geometry/halfedge_mesh.cpp:343`），
  并被半边网格构造（`halfedge_mesh.cpp:37-53`）与拾取（`controller.cpp:372`）读取。
- 缺口**只在于写出侧从未读过它**：`Group::save_models` 仍然遍历 `object->mesh.faces` 并把
  `mNumIndices` 写死为 3（`src/scene/group.cpp:253-264`，其中 `:259` 是硬编码点）。

**结论：保存四边面不需要新增任何字段、不需要改数据结构，只需要改一段写出循环。** 这让原本"通路缺失"的大改动退化为约 10 行的局部修改。

---

## 1. 数据通路缺口（精确版）

```
导入：文件 n 边形 --(group.cpp:105-137)--> Mesh::polygons（真源）
                                      └--> Mesh::faces（三角形，派生）+ face_of_triangle
编辑：半边网格 --(halfedge_mesh.cpp:323-350)--> 重写 polygons / faces / face_of_triangle
保存：Mesh::faces --(group.cpp:253-264)--> aiMesh，每面写死 mNumIndices = 3   ← 唯一缺口
```

也就是说：内存里四边形的拓扑是完整的，**只是写文件时被丢弃**。当前行为：存盘后四边面变成 2 个三角形，重载后 `polygons` 是 2 个 3 环，四边形永久丢失。

### 最小补法

只改 `Group::save_models` 的面循环（不新增字段）：

```cpp
// 现状（group.cpp:253-264）：只读 faces，mNumIndices 写死 3
// 目标：
const bool use_polygons = !object->mesh.polygons.empty();
const size_t num_faces  = use_polygons ? object->mesh.polygons.size()
                                       : object->mesh.faces.size();
ai_mesh->mNumFaces = static_cast<unsigned int>(num_faces);
ai_mesh->mFaces    = new aiFace[num_faces];
for (size_t i = 0; i < num_faces; ++i) {
    if (use_polygons) {
        const std::vector<unsigned int>& ring = object->mesh.polygons[i];
        ai_mesh->mFaces[i].mNumIndices = static_cast<unsigned int>(ring.size());
        ai_mesh->mFaces[i].mIndices    = new unsigned int[ring.size()];
        for (size_t k = 0; k < ring.size(); ++k) ai_mesh->mFaces[i].mIndices[k] = ring[k];
    } else {
        // 纯三角模型走原路径，行为逐字节不变
        const std::array<unsigned int, 3>& tri = object->mesh.faces[i];
        ai_mesh->mFaces[i].mNumIndices = 3;
        ai_mesh->mFaces[i].mIndices    = new unsigned int[3]{tri[0], tri[1], tri[2]};
    }
}
```

**会动到的 A 的文件**：仅 `src/scene/group.cpp` 的 `save_models` 一处（`:252-264`）。
`Mesh`、`HalfedgeMesh`、`Group::load_models`、`triangulate.h` 均不需要改动。

### 唯一未验证的外部前提

assimp 的 **obj 导出器是否原样写出 `f a b c d`**。若导出器内部强制三角化，则上面的写法会在导出环节被再次打散。
验证方式（5 分钟）：写一个两面的 obj（一个四边形），用一段最小程序 `load_models` 后 `save_models`，再 `cat` 输出文件看 `f` 行的索引个数。
**若失败**，退路是绕开 `Assimp::Exporter`、自写 obj 文本写出（约 40 行，仍只动 `group.cpp`）。

---

## 2. 两条路线的成本对比

| 维度 | 路线①：A 实现，B 只提供访问器 | 路线②：B 代做（沿用 `294529d` 交接惯例） |
|---|---|---|
| 改动文件 | `src/scene/group.cpp`（A） | 同上（B 代改） |
| 依赖 | 依赖 A 在本轮产出 | 无外部依赖，本轮可完成 |
| 12/13 冻结前完成概率 | **低**。A 自 11/30 起无任何提交；即便今天开工，还需自己先摸清 `polygons` 语义、验证 obj 导出器，实测告诉我这至少是一轮完整会话的工作量 | **高**。改动是单文件单函数，已有 `polygons` 现成可用，剩下的是 obj 导出器验证 |
| 预计风险 | 风险在"等待"本身：若 A 12/13 仍无产出，保存判据直接为零 | 风险集中在 obj 导出器行为（见上）；不影响导入/拾取/移动三条已过判据 |
| 与 A 后续提交的冲突面 | 无（B 不碰 group.cpp） | `save_models` 全函数 20 行级冲突。若 A 之后也改这里，需以 B 版本为基线重做，成本低（函数短、语义清晰） |
| 合并成本 | 0（若 A 按时交付） | 一次 PR 审查 + 一次重载回归；合并顺序上应先于 A 的保存改动 |

**成本量级对比**：路线① ≈ 0 行（但交付概率低）；路线② ≈ 15 行代码 + 1 条 round-trip 断言 + 1 张 GUI 截图。

---

## 3. round-trip 验收方案

判据：**保存 → 重新加载 → `polygons` 的条数与每个环的顶点数完全不变，且 `faces` 三角形数 = Σ(n-2)**。

### 3.1 可直接加进 `test/quad_verify.cpp` 的断言草稿（本轮不落库）

```cpp
// ---- round-trip: save a quad mesh and load it back -------------------------------------------
// 放在 main() 末尾，用一个临时目录里的 obj 文件。
{
    Group source("roundtrip");
    const bool loaded = source.load_models("test/quad_samples/quad_single.obj");
    check(loaded && !source.objects.empty(), "round-trip: source model loaded");

    const Mesh& before = source.objects[0]->mesh;
    const std::vector<std::vector<unsigned int>> polygons_before = before.polygons;
    const size_t triangles_before = before.faces.size();

    const std::string path = "test/quad_samples/_roundtrip_tmp.obj";
    check(source.save_models(path), "round-trip: save_models succeeded");

    Group reloaded("roundtrip");
    check(reloaded.load_models(path), "round-trip: reload succeeded");

    const Mesh& after = reloaded.objects[0]->mesh;
    check_eq(static_cast<long long>(after.polygons.size()),
             static_cast<long long>(polygons_before.size()),
             "round-trip: polygons count preserved");
    check_eq(static_cast<long long>(after.faces.size()),
             static_cast<long long>(triangles_before),
             "round-trip: triangle count preserved");

    bool rings_equal = after.polygons.size() == polygons_before.size();
    for (size_t f = 0; rings_equal && f < polygons_before.size(); ++f) {
        rings_equal = after.polygons[f] == polygons_before[f];
    }
    check(rings_equal, "round-trip: every polygon ring is identical");
}
```

失败判据很直观：若写回退化成三角形，`polygons.size()` 会从 1 变 2，`rings_equal` 直接为假。

### 3.2 GUI 侧验收（1 张截图）

File → Save Scene 存到临时目录 → File → Import File as a Group 重新载入 → 进 Model 模式截图：
四边形应显示 **4 条逻辑边、无对角线**（若退化成 2 个三角形，线框会出现 5 条边并带对角线）。

---

## 4. 结论

**推荐路线②（B 代做，沿用 `294529d` 的交接文书惯例）**：保存判据是四条官方判据之一，明天冻结，而 A 至今零产出；缺口本身只有约 15 行、且 `polygons` 已经是现成接口，B 代做能把"零进展"变成"可交付"，代价是一次 PR 审查与一次重载回归；commit 正文照 `294529d` 的写法注明该改动原属 A、并写明移交方式。
