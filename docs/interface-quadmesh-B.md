# 四边形网格支持｜B 分支接口文档（渲染、拾取、移动）

> 读者：A（逻辑 Mesh / 导入 / 保存）、C（半边网格 / 集成 / 交付）
> 分支：`feature/quad-interaction`（任务 3B）
> 落盘路径：`docs/interface-quadmesh-B.md`
> 版本：2026-12-03

本文只描述 **B 分支已经落到代码里的契约**。凡是"设计意图但未实现"或"代码已写但未实测"的，都在文中显式标注，不做美化。

阅读约定：

- 所有行号对应提交 `4ef7d8c`（`feature/quad-interaction` HEAD）。
- 标 **【已实测】** 的结论必须有 T1–T6 截图证据（见第 10 节索引）；标 **【部分实测】** 的说明哪部分有证据；标 **【未实测】** / **【未实施】** 的不得当作已完成。

---

## 1. 数据契约（最重要）

四类数据的所有权关系一句话概括：

> **`Mesh::polygons` 是逻辑拓扑的唯一真源；`Mesh::faces`、`Mesh::face_of_triangle`、`Mesh::edges` 都是它的派生视图。**

```
polygons（n 边形环，真源）
   ├─ 三角化 ──> faces（三角形流，渲染/求交用）
   │               └─ 同一次剖分产出 ──> face_of_triangle（三角形 → 逻辑面）
   └─ 边界边去重 ──> edges（只含逻辑边，绝不含剖分对角线）
```

### 1.1 `Mesh::polygons` —— 逻辑面顶点环

- 声明：`src/geometry/mesh.hpp:63`
  ```cpp
  std::vector<std::vector<unsigned int>> polygons;
  ```
- 语义：外层下标 = **逻辑面序号**（0..n-1，连续）；内层是该面按逆时针排列的**顶点下标环**，长度 3 表示三角形、4 表示四边形、可更长。
- 谁写：
  - 导入：`src/scene/group.cpp:133`（每个文件面 push 一次）
  - 建模模式同步：`src/geometry/halfedge_mesh.cpp:343`（`sync()` 每帧重建）
- 谁读：
  - 半边网格构造：`src/geometry/halfedge_mesh.cpp:37-47`（`mesh_face_vertices`）、`:50-53`（`mesh_face_count`）
  - 拾取时的边判定：`src/ui/controller.cpp:372`（取面环长度做相邻判断）
- **为空代表什么**：表示"没有逻辑拓扑信息，退化为逐三角形"。此时 `mesh_face_count()` 返回 `faces.size()`（`halfedge_mesh.cpp:52`），`mesh_face_vertices()` 返回该三角形的三个顶点（`halfedge_mesh.cpp:45-46`）。渲染层与求交层不受影响。
- **不变量**：`polygons` 非空时，`polygons[0..n-1]` 与 `face_of_triangle` 的取值域一致；`Σ(size_i - 2) == faces.size()`。

### 1.2 `Mesh::faces` —— 渲染用三角形流（派生）

- 声明：`src/geometry/mesh.hpp:51`
  ```cpp
  std::vector<std::array<unsigned int, 3>> faces;
  ```
- 语义：`faces[i]` 是第 i 个**三角形**的三个顶点下标，`i` 与 `PreviewRenderer` 上传的索引缓冲、以及射线求交的 `Intersection::face_index` 完全一致。
- **它不是逻辑拓扑**：一个四边形在里面是 2 个三角形。任何"按面出现次数/面数"统计的代码都必须改用 `polygons`。
- 谁写：导入 `group.cpp:135`；`sync()` `halfedge_mesh.cpp:344`（`append_triangulated_face`）。
- 谁读：`PreviewRenderer::fill_drawable_mesh`、`naive_intersect`、BVH 构建。B 分支**未修改**这些读取点，因此渲染与求交层零改动。

### 1.3 `Mesh::face_of_triangle` —— 三角形 → 逻辑面

- 声明：`src/geometry/mesh.hpp:72`
  ```cpp
  std::vector<unsigned int> face_of_triangle;
  ```
- 语义：`face_of_triangle[t]` = 第 t 个三角形所属逻辑面在 `polygons` 中的下标。长度恒等于 `faces.size()`。
- **越界与缺省语义**（重要，A/C 都依赖）：
  - 容器**为空** ⇒ 视为"未提供映射"。读取方必须退化为 `t` 本身（即每个三角形自成一个逻辑面），见 `controller.cpp:363-366`。
  - 容器非空但 `t >= size()` ⇒ 属于**数据不一致**（写入方 bug），读取方按"无映射"处理；`controller.cpp:363-366` 用长度相等判断，`is_logical_edge` 在面序号越界时返回 `true`（`controller.cpp:369-371`），即保守地认为"这条边是逻辑边"。
  - 不提供 `-1` 哨兵值：没有"无归属三角形"这种状态。
- 谁写：`group.cpp:136`；`halfedge_mesh.cpp:345-347`。
- 谁读：拾取（`controller.cpp` 的 `logical_face`、`is_logical_edge`）。渲染层不读。

### 1.4 `Mesh::edges` —— 逻辑边（不含剖分对角线）

- 声明：`src/geometry/mesh.hpp:49`
  ```cpp
  std::vector<std::array<unsigned int, 2>> edges;
  ```
- 语义：每条元素是一条**无向逻辑边**的两个端点顶点下标。**绝不含三角化产生的对角线**。
- 谁生成（两条路径，都只写逻辑边）：
  - 导入：`group.cpp:112-124`，只收集多边形自身的相邻顶点对（`(i, i+1) % size`），并用 `exist_edges` 去重。
  - 建模模式同步：`halfedge_mesh.cpp:314-318`，遍历半边网格的 `Edge` 链表——而半边网格本身就按 `polygons` 的环构建，对角线根本不是 `Edge`。
- 谁读：`PreviewRenderer::render_selected_object`（建模模式线框）、`Object::update` 碰撞检测。
- 相关修复：`Mesh::clear()` 曾不清 `edges`，导致每次 `sync()` 追加重复边；`Mesh` 拷贝构造曾漏拷 `edges`。两处已在 `src/geometry/mesh.cpp:19-28` 与 `:12-17` 修复。

### 1.5 一致性不变量（写入方必须保证）

1. `polygons` 与 `face_of_triangle` 只能**成对**更新，且必须在同一次 `sync()` 内完成（`halfedge_mesh.cpp:323-350` 是唯一同时清空并重建两者的地方）。
2. `sync()` 开头 `mesh.clear()`（`halfedge_mesh.cpp:290`）会清空 `positions/normals/edges/faces/polygons/face_of_triangle`（`mesh.cpp:19-28`），所以"累积"类 bug 不会复现。
3. `edges` 与 `polygons` 的边界边集合一致；不满足时线框就会画出多余线段。

---

## 2. 三角化规则

### 2.1 固定规则：以 v0 为扇心的扇形剖分

- 实现在 `src/geometry/triangulate.h`：
  ```cpp
  // triangulate.h:35-36
  inline std::vector<std::array<unsigned int, 3>>
  triangulate_polygon(const std::vector<unsigned int>& polygon);

  // triangulate.h:77-80
  inline void append_triangulated_face(
      const std::vector<unsigned int>& polygon, unsigned int face,
      std::vector<std::array<unsigned int, 3>>& triangles, std::vector<TriangleToFace>& mapping);
  ```
- 规则：对顶点环 `v0..v(n-1)`，固定产出 `(v0, v_i, v_{i+1})`，`i = 1..n-2`（`triangulate.h:85-91`）。
  - 三角形 → 1 个：`(v0,v1,v2)`
  - 四边形 → 2 个：`(v0,v1,v2)` 与 `(v0,v2,v3)`，**对角线固定为 (v0,v2)**
  - n 边形 → n-2 个
- 局部下标记录：`TriangleToFace`（`triangulate.h:56-62`）同时记录 `face`（逻辑面序号）与 `local_vertices`（三个顶点在该面环中的局部下标 `{0, i, i+1}`）。

### 2.2 为什么必须全组唯一定义

拾取、半边网格、渲染三方都引用同一套剖分结果：

- 渲染看到的是 `faces`（由它剖分）；
- 拾取拿到的是 `faces` 的三角形下标，要靠同一份 `local_vertices` 反推"这条边是不是逻辑边"（`controller.cpp:372-380`）；
- 半边网格的 `Face` 环也来自同一组 `polygons`。

三方只要有一处用不同的剖分规则，就会出现"渲染看到 2 个三角形、拾取却按另一条对角线判边"的错配——表现为点在某些位置选中错误的边。

### 2.3 为什么不能按"较短对角线"

几何规则（选较短对角线）会随顶点移动而**翻转**：

- 拖动四边形某个顶点时，两条对角线长度关系可能互换；
- 一旦翻转，同一个三角形下标对应的 `local_vertices` 语义就变了，而 `sync()` 是无状态重建、不会记录"上次选了哪条"；
- 结果是拖拽过程中拾取命中的元素突然跳变。

因此选择**固定规则优先于形状质量**。若将来要改善四边形剖分质量，必须同时把"选择结果"持久化进 `Mesh`（例如记录每个面的剖分标志位），否则不能只改几何判定。

### 2.4 两处调用点

| 调用点 | 用途 | 行号 |
|---|---|---|
| `Group::load_models` | 导入时把文件多边形剖分成 `faces`，并逐三角形写 `face_of_triangle` | `group.cpp:128`、`:134-137` |
| `HalfedgeMesh::sync` | 建模模式每次同步时重建 `polygons` / `faces` / `triangle_to_face` / `face_order` | `halfedge_mesh.cpp:344-349` |

注意两者使用的映射容器不同：

- 导入侧只填 `Mesh::face_of_triangle`（`unsigned int` 序号，给渲染/拾取反查用），**不**填 `HalfedgeMesh::triangle_to_face`（后者依赖半边网格存在）。
- `sync()` 同时填 `Mesh::face_of_triangle`（`halfedge_mesh.cpp:345-347`）与 `HalfedgeMesh::triangle_to_face` + `face_order`（`:344`、`:348`）。

---

## 3. 导入侧变更（A 的地盘，**需 A 确认**）

### 3.1 移除 `aiProcess_Triangulate`

- 位置：`src/scene/group.cpp:46-53`
  ```cpp
  // Note: `aiProcess_Triangulate` is deliberately *not* requested. ...
  const aiScene* scene = importer.ReadFile(
      file_path, aiProcess_CalcTangentSpace | aiProcess_JoinIdenticalVertices
                     | aiProcess_GenSmoothNormals | aiProcess_DropNormals
  );
  ```
- 原因：assimp 若在导入阶段三角化，四边形在进入 `Group::load` 之前就已经变成 2 个三角形，`mNumIndices` 恒为 3，**逻辑拓扑不可恢复**。B 分支正是靠 `mNumIndices` 识别四边形。
- 影响面（请 A 核对）：
  1. 任何依赖"导入后 `faces` 全为三角形"的下游代码——目前渲染/求交/BVH 都按三角形消费 `faces`，而 `faces` 仍由我们自己剖分，所以行为不变。
  2. `mesh.edges` 的来源从"三角形边"变成"多边形边"，边数会变少（四边形从 5 条变 4 条）。纯三角模型不受影响。
  3. 非平面四边形与凹四边形的渲染结果由扇形剖分决定，可能与 assimp 的剖分不同（形状差异，非错误）。
  4. FBX/DAE 里若存在 n>4 的面，现在会作为 n 边形保留并剖分，而不是被拒绝。

### 3.2 混合网格导入行为

- 面循环：`group.cpp:94-139`。只跳过 `mNumIndices < 3` 的退化面（`:96-104`）；四边形及以上正常保留。
- 每个面：先收集顶点环与逻辑边（`:105-124`），再剖分并成对写入（`:128-137`）。
- 【已实测】四类样例的导入结果：

| 样例 | 逻辑面 (`polygons`) | 三角形 (`faces`) | 逻辑边 (`edges`) |
|---|---|---|---|
| `quad_single.obj` | 1 | 2 | 4 |
| `quad_double_shared.obj` | 2 | 4 | 7 |
| `mixed_tri_quad.obj` | 2 | 3 | 6 |
| `triangles_only.obj` | 2 | 2 | 5 |

（来源：`test/quad_verify.cpp` 的 headless 断言，**非** GUI 实测；GUI 侧 T6 只验证了显示。）

---

## 4. 拾取契约（判据③）

### 4.0 判定顺序：屏幕空间优先（2026-12-12 起，`d36343e`）

`pick_element` 现在**先用屏幕空间判定元素**，射线只作为"光标附近没有任何元素"时的补充路径：

1. `pick_in_screen_space` 找到顶点 → 选顶点（半径 `1.5 × picking_radius_pixels`）；
2. 找到逻辑边 → 选边（半径 `picking_radius_pixels`）；
3. 找到光标落在其投影多边形内的面 → 选面；
4. 都没有 → 才走原射线路径；射线也没命中 → `unselect()`。

**为什么改**：在此之前，元素由两套机制分别决定——射线路径（世界距离容差，命中点可能落在另一个三角形上）与屏幕空间回退（只在射线未命中时触发）。两者在几个像素内会互相切换，导致同一角点时而选到顶点、时而选到边或面。改为屏幕空间权威后，判定与用户看到的像素一致。

**代价与风险**：元素判定不再有深度信息，重叠几何（同一像素上两个面）不再区分前后；当前场景只有单个物体，暂不触发。三类移动、纯三角基线均已回归（见第 9/10 节）。

### 4.1 入口与整体流程

`Controller::pick_element`（`src/ui/controller.cpp:531`）在 `WorkingMode::MODEL` 下由 `on_picking` 调用。流程：

1. 用 `naive_intersect(ray, mesh, I4f)` 求交。
2. **未命中时不立即 `unselect`**（`controller.cpp:542`）：改走屏幕空间近邻回退（见 4.5），找到候选就选中，仍无候选才 `unselect`（`:569`）。
3. 命中的三角形下标 `t = isect.face_index`（`:573`），命中点 `hit_point = ray.origin + t * ray.direction`（`:574`）。
4. 由 `hit_point` 与三角形三个角点的**世界空间距离**做类别判定（不再用重心坐标）：
   - 顶点：取最近角点；
   - 边：取最近三角形的边（局部边 i = `(c[i], c[i+1])`）；
   - 判定优先级：顶点（`:615`，用 1.5 倍容差）→ 边（`:621`）→ 面（`:642`）。
5. 命中边时先问 `is_logical_edge`，是逻辑边才选 `Edge`，否则**升级为选面**；若 `find_edge_between` 返回空也降级为选面（`:630`）。

### 4.2 像素半径容差

- `picking_radius_pixels = 12.0f`（`controller.cpp:329`）
- `Controller::picking_tolerance_pixels`（`controller.cpp:651`）：
  ```
  半高 = depth * tan(fov_y / 2)          // depth 取 isect.t
  容差 = 2 * 半高 / window_height * 12px
  ```
- 调用点：`controller.cpp:580`（`const float tolerance = picking_tolerance_pixels(isect.t);`）
- **顶点使用 1.5 倍容差**：`controller.cpp:614-615`
  ```cpp
  const float vertex_tolerance = 1.5f * tolerance;
  if (closest_corner_d <= vertex_tolerance) {
  ```
  原因：角点必然同时紧邻两条边，若共用同一半径，`corner_d` 几乎总是大于 `edge_d`，顶点分支不可达。
- 设计意图：屏幕像素宽度恒定，远近一致。**【部分实测】** T1r/T2r 均在同一视角下进行，未做近远对比，故"远近手感一致"未验证。

### 4.3 逻辑边判定（对角线不进候选）

`is_logical_edge`（`controller.cpp:360-381`）：

1. 由 `triangle_to_face[t].face` 得到逻辑面序号，由 `polygons[face]` 得到面环长度 `degree`（`:367-372`）；
2. 取该三角形这条边两个端点在面环中的局部下标 `local_first/local_second`（`:373-374`）；
3. 二者在环上相邻（`difference == 1 || difference == degree - 1`）才是逻辑边（`:378-380`）。

因此**剖分对角线永远不是候选边**：它在面环上不相邻。命中对角线时流程落到 `:475` 选面。

**【已实测】** T2r：点在对角线两侧各一次，均得到 `Face (ID: 4)`，无 Edge 选中（`evidence/round4/T2r_对角线侧下.png`、`T2r_对角线侧上.png`）。

### 4.5 未命中时的屏幕空间近邻回退（E3 新增）

- 入口：`controller.cpp:542-568`。`naive_intersect` 返回空时不再直接清空选中。
- 实现：`pick_in_screen_space`（`controller.cpp:462`），辅助函数 `project_to_screen`（`:400`）、`distance_to_segment_2d`（`:417`）、`point_in_polygon`（`:431`）。
- 遍历顺序与半径，与射线路径一致：
  1. **顶点**：投影每个 `Vertex`，取像素距离 ≤ `1.5 × picking_radius_pixels` 的最近者；
  2. **逻辑边**：投影 `Edge` 两端，取像素距离 ≤ `picking_radius_pixels` 的最近者（因此剖分对角线仍不在候选内——它不属于 `Edge` 链表）；
  3. **面**：把面环投影成屏幕多边形做 even-odd 判定，命中即选面。
- 三者都没有才 `unselect()`（`controller.cpp:569`），因此空白处点击仍会清除选中。
- 为什么需要它：点击正好落在三角形边界上时，共享该边的两个三角形可能都拒绝射线，纯射线路径会"什么都没选中"。实测三处均属此类（角点正中心、边中点、移动后重拾取）。
- **【已实测】** 上次漏检的底边中点坐标现选中 `Edge (ID: 11)`（`evidence/round4/T1r_标定_底边中点.png`）。
- **局限（已修复 @ `d36343e`）**：该回退最初只在**射线未命中**时触发，射线一旦命中就不纠偏，导致判定在两种机制间跳变（角 2 右上即由此落到 Face）。现改为屏幕空间优先，见 4.0。

### 4.4 与旧重心坐标实现的差异（行为变更清单）

| 旧实现（`main` 分支） | 新实现 | 行为差异 |
|---|---|---|
| `mesh.faces[i]` 当三顶点数组 + `% 3` 绕环找边 | 由 `face_of_triangle`/`triangle_to_face` 反查逻辑面 | 四边形不再错位 |
| `w(max) > 0.9` 判顶点 | 顶点：世界距离 ≤ 像素半径换算值 | 阈值随缩放自适应 |
| `w(min) < 0.1` 判边、`> 0.05` 选半边 | 边：世界距离 ≤ 同一容差；**不再区分半边** | **半边拾取被移除**（见下） |
| 面兜底用 `indices[0]/indices[1]` 找半边 | 直接用映射选逻辑面 | 四边形整面高亮 |
| 无对角线概念 | 对角线命中升级为面 | 新行为 |

**必须让 A/C 知道的两点**：

1. **半边拾取（`Halfedge*`）不再由鼠标产生**。旧实现有 0.05~0.1 的灰区用来选半边，新实现只有顶点/边/面三类。若演示需要选半边，仍可在面板里通过 `Edge → Halfedge` 按钮进入（`toolbar.cpp:327-329`；顶点与面同理见 `:310-312`、`:377-379`）。
2. **`select_face` 高亮改为整环三角化**（`controller.cpp:493-506`）。旧实现只 push 一个 `{0,1,2}` 三角形，四边形只会亮一半。

【已实测】面：T2r、T5r、T6 场景下均正确。
【部分实测】顶点：角 1/3/4 均选中正确 Vertex（`evidence/round4/T1r_顶点_角1_左上.png` 等）；角 2（右上）连续三次（正中、重试、内 4px）落到 `Face (ID: 4)`，**未通过**，原因见 4.5 结尾的局限说明。
【已实测】边：上次漏检的底边中点现选中 `Edge (ID: 11)`；T3-c 中边移动前后的边选中均正常。

---

## 5. 移动与重建契约（判据④）

### 5.1 三类移动的入口

移动**不是**在视口里拖拽，而是 Model 面板的 Position 数值框（`ImGui::DragFloat`）：

| 元素 | 位置 | 行为 |
|---|---|---|
| 顶点 | `toolbar.cpp:306-322` | 直接写 `Vertex::pos`（`:309`），`xyz_drag` 于 `:316`，改了就 `halfedge_mesh->modified = true`（`:320`） |
| 边 | `toolbar.cpp:323-372` | 取边中点拖动（`:326`、`:357`），满足 `!modified` 守卫（`:362`）后把 `delta` 加到两个端点（`:364-368`），置脏于 `:371` |
| 面 | `toolbar.cpp:373-394` | 取面心拖动（`:376`、`:382`），沿面环绕环把 `delta` 加到所有顶点（`:386-390`），置脏于 `:393` |

### 5.2 重建链路

```
拖动 Position
  → Vertex::pos 被修改
  → scene.halfedge_mesh->modified = true        (toolbar.cpp:320 / :371 / :393)
  → 下一帧 PreviewRenderer::render
  → if (mode==MODEL && halfedge_mesh) sync()    (preview_renderer.cpp:64-66)
  → sync() 重写 positions/normals/edges/faces/polygons/face_of_triangle
  → mesh.modified = true                        (halfedge_mesh.cpp:352)
  → PreviewRenderer::update_drawable_meshes 重新上传 GPU
```

- `sync()` 入口：`halfedge_mesh.cpp:290`（`if (!modified) return;` 之后的 `mesh.clear()`）。
- 进入建模模式时为什么映射一定存在：`toolbar.cpp:111-117` 在构造 `HalfedgeMesh` 后立即置 `modified = true`，保证首帧就同步一次，`triangle_to_face`/`face_order` 不会为空。

### 5.3 "移动后重建无需新增代码"这个论断的现状

- **面移动：【已实测】** T3 中 `Face (ID: 76)` 的 x 由 0.50 拖到 1.66，四边形整体平移，仍是 4 条逻辑边、无对角线（`evidence/round3/T3_面移动_前.png` / `T3_面移动_后.png`）。
- **移动后重拾取：【未通过】** 在新位置点击未命中（`evidence/round3/T3_面移动后重拾取.png`），真因是 D3。
- **边移动 / 顶点移动：【未实测】**，因顶点选中被 D1 阻塞。

因此该论断目前只能说：**重建链路本身成立且面移动已验证；但"移动后仍能正确拾取"尚未通过**。

---

## 6. 已知缺陷与修法（本轮未实施任何一项）

三处缺陷都只在拾取层内部，**不改数据契约、不改 `Group::load` 语义、不改 `triangulate.h`、不改函数签名**，因此不影响 A/C 对接。

### D1｜顶点与边共用同一容差，顶点几乎不可达（归 B）—— **已修复 @ `8fdfb93`**

- 原问题：顶点判定与边判定使用**同一个** `tolerance`。角点必然同时紧邻两条边，稍向内偏移就使 `corner_d ≳ edge_d`，顶点分支不成立。
- 修复：顶点单独使用 `1.5f * tolerance`（现 `controller.cpp:614-615`）。
- 实测：角 1/3/4 均正确选中顶点；角 2 仍失败。**后续在 `d36343e` 中查明角 2 的根因不是容差，而是两套判定机制互相切换**，已由"屏幕空间优先"一并修复（四角现全部通过）。

### D2｜离开建模模式清空选中，导致重入无法构建半边网格 —— **已修复 @ `bfd4e01`**

- 原问题：位置 `Controller::unselect()` 在 `controller.cpp:298-300`：
  ```cpp
  if (mode != WorkingMode::MODEL) {
      scene->selected_object = nullptr;
  }
  ```
  而 `Toolbar::switch_mode` 只在 `scene.selected_object` 非空时构建，且末尾会调用 `on_selection_canceled()`。于是不重新选中物体、直接离开再进 Model，面板显示 `No halfedge mesh has been built yet`（`evidence/round3/` 中该轮截图）。
- 修复：C1 方案①，退出建模模式时**保留选中的物体**；`bfd4e01` 在 `Toolbar::switch_mode` 里于 `on_selection_canceled()` 之后恢复 `scene.selected_object`，因此重入建模模式一定能构建半边网格，**不再出现 `No halfedge mesh has been built yet`**。
- 同一提交还解决了元素选中：离开 MODEL 会销毁半边网格，`Vertex*` / `Edge*` / `Face*` 随即悬垂，所以选中态以**网格级下标**（顶点下标 / 边两端点下标 / `Mesh::polygons` 下标）记录在 `Toolbar::ElementBookmark` 中，重入建模模式、网格重建后再解析回指针并自动恢复选中。注意元素 **id 会变**（id 由全局计数器分配，重建后重新编号），身份由下标保证。
- 新语义小结：**退出建模模式保留选中的物体；重入建模模式自动恢复该元素（面/边/顶点）的选中态。**
- 实测（`evidence/round6/`）：面、顶点、边三类往返均恢复到同一元素（Position 读数一致）；几何修改后再往返仍指向同一被移动顶点；纯三角基线不退化。
- 残留：半边（`const Halfedge*`）选中未纳入书签，切走再切回会丢失，见第 9 节 B 类。

### D3｜点在边/顶点线上会整体漏检（归 B）—— **已修复 @ `ae4296e`**

- 原问题：`naive_intersect` 返回空即 `unselect()` 并 `return`，导致点击正好落在三角形边界上时"什么都没选中"。
- 修复：未命中时改走屏幕空间近邻回退（`controller.cpp:542-568` + `pick_in_screen_space`，见 4.5）。
- 附带修复：`find_edge_between`（`controller.cpp:386`）不再静默返回 `a->halfedge->edge`，而是返回 `nullptr`；调用处降级为选面（`controller.cpp:630`）。
- 实测：上次漏检的底边中点现选中 `Edge (ID: 11)`；T3-b 移动后重拾取重新选中 `Face (ID: 4)`。
- **残留局限**：回退只在射线未命中时触发；射线命中但命中点被判到别的三角形时不做纠正——角 2 右上即属此类。若下一轮要彻底解决，应让屏幕空间判定成为唯一权威（射线只用来拿深度），或修正 `generate_ray` 的坐标一致性。

---

## 7. 给 A 的保存改造要求（判据"保存"）

### 7.1 现状：保存会把四边面写成两个三角形

- `Group::save_models` 只写 `mesh.faces`：`group.cpp:252-264`
  ```cpp
  size_t num_faces = object->mesh.faces.size();          // group.cpp:253
  ...
  for (size_t face_id = 0; face_id < num_faces; ++face_id) {
      auto face                            = object->mesh.faces[face_id];   // group.cpp:258
      ai_mesh->mFaces[face_id].mNumIndices = 3;                             // group.cpp:259  ← 写死 3
      ai_mesh->mFaces[face_id].mIndices    = new unsigned int[3]{ ... };    // group.cpp:260-263
  }
  ```
- 后果：四边面存盘后变成 2 个三角形，**再次载入时 `polygons` 是 2 个 3 环，四边形永久丢失**。

### 7.2 A 需要改成什么

1. 面循环改为遍历 `object->mesh.polygons`；
2. `mNumIndices = polygons[f].size()`，`mIndices` 按环顺序填充；
3. **`polygons` 为空时降级**为现有的逐三角形写法（读 `faces`，`mNumIndices = 3`），以保证纯三角模型行为逐字节不变。

### 7.3 A 需先实测的前提

- **assimp 的 obj 导出器是否原样写出 `f a b c d`**。若导出器强制三角化，则方案要改为"自写 obj 写出"或在导出前检查。
- 非平面四边形的顶点顺序（环绕向）在写出/重载后是否保持一致——这决定重载后 `polygons` 的环是否能与半边网格正确对齐。

### 7.4 验收方式

四边面存盘 → 重载 → **`polygons` 仍为 1 个 4 环，而不是 2 个 3 环**；同时 `faces.size() == 2`、`edges.size() == 4`。

---

## 8. 给 C 的集成注意事项

### 8.1 BVH 重建时机：注释与实现不符（坑）

- `src/scene/object.h:128` 的注释写着"每次退出建模模式时，不加检查地删除原先的 BVH 并重新构建"。
- 实际上 `Toolbar::switch_mode` 离开 MODEL 时只做 `scene.halfedge_mesh.reset()`（`toolbar.cpp:89-95`），**没有任何 `rebuild_BVH()` 调用**。
- 现存的重建点只有：加载完成时 `group.cpp:168`（`object.rebuild_BVH();`）与手动调用 `object.h:77` 的 `rebuild_BVH()`。
- 后果：在建模模式里移动顶点/边/面后，物体的 BVH 仍是旧位置。当前 `pick_element` 用 `naive_intersect` 全遍历（`controller.cpp:406`），所以**建模模式拾取不依赖 BVH**、暂时不受影响；但 `Object::update` 的碰撞检测与将来把 BVH 接进拾取都会踩到。
- 建议：由 C 决定在退出建模模式时补一次 `rebuild_BVH()`；同时修正 `object.h:128` 的注释。

### 8.2 与 A 分支的合并顺序与冲突预判

- **两边都改了 `Mesh`（`mesh.hpp`/`mesh.cpp`）与 `Group::load_models`（`group.cpp`）**，冲突几乎必然。
- 建议顺序：先合 A 的公共接口与保存，再合 B 的拾取；B 合并时保留 A 对 `save_models` 的改动，A 合并时保留 B 对 `load` 的 `polygons`/`face_of_triangle` 写入。
- 具体冲突点预判：
  1. `Mesh` 成员顺序与注释（B 新增 `polygons`/`face_of_triangle`）；
  2. `Mesh::clear()` / 拷贝构造（B 修了 `edges`，A 若也动这两处需合并）；
  3. `Group::load_models` 的 importer flags（`aiProcess_Triangulate` 的移除只能有一份）；
  4. `Group::save_models` 的面循环（A 改，B 未动）；
  5. `HalfedgeMesh` 构造与 `sync()`（C 负责，B 临时承担了 `%3 → %n` 与三角化写入）。
- 集成后必须回归的四类样例：`test/quad_samples/` 下的四个 obj（单四边、共边双四边、三四混合、纯三角）。

### 8.3 里程碑风险（对照计划书）

- 12/2 定接口：**已过**，本文即补交的接口文档。
- 12/6 首次集成：当前 B 分支可编译、`dandelion.exe` 可运行；拾取层的 D1/D3 与选中语义的 D2 均已修复。
- 12/13 功能冻结：拾取层（D1/D3）与选中保留（D2）已在本分支闭合，逐项证据见第 9/10 节与 `evidence/round4`–`round6`。

---

## 9. 已知限制与未验证项（按可信度分三类）

### A. 已实测通过（有截图证据）

| 项 | 证据 |
|---|---|
| 四边面导入并正确显示、无裂缝 | `evidence/round3/T0_导入单四边面.png` |
| 建模模式线框仅 4 条逻辑边、无对角线 | `T0_进入Model模式.png`、`T4_第3轮进出Model.png` |
| 点四边面对角线两侧 → 同一逻辑面 | `evidence/round4/T2r_对角线侧下.png`、`T2r_对角线侧上.png` |
| 面高亮覆盖整个四边形 | 同上 |
| 顶点拾取（角 1/3/4） | `evidence/round4/T1r_顶点_角1_左上.png`、`T1r_顶点_角3_右下.png`、`T1r_顶点_角4_左下.png` |
| 边线正中点击不再漏检 | `evidence/round4/T1r_标定_底边中点.png` |
| 面移动后仍 4 条边、无对角线 | `T3_面移动_后.png`、`evidence/round4/T3b_面移动_后.png` |
| 移动后在新位置重新拾取 | `evidence/round4/T3br_移动后重拾取.png`（Face ID 4） |
| 顶点移动 | `evidence/round4/T3c_顶点移动_后.png`（Vertex 0 的 x: 0.00→0.76） |
| 边移动 | `evidence/round4/T3c_边移动_后.png`（Edge 11 的 y: 0.00→−0.94） |
| 重复进出建模模式（每轮重选物体）不退化 | `T4_第1/2/3轮进出Model.png` |
| 纯三角模型线框与面拾取（重心 0.67/0.33 精确） | `T5_纯三角_Model线框.png`、`evidence/round4/T5r_纯三角_面拾取.png` |
| 混合模型显示与线框（共享边只画一次） | `T6_混合模型_显示.png`、`T6_混合模型_Model线框.png` |
| 退出建模模式保留选中、重入自动恢复（面 / 顶点 / 边） | `evidence/round6/R1_面_切走前.png`→`R1_面_切回后.png`、`R2_顶点_切走前/切回后.png`、`R2_边_切走前/切回后.png` |
| 几何修改后往返仍指向同一元素（不重选物体） | `evidence/round6/R3_几何修改后.png`→`R3_修改后切回.png`（顶点 x=0.76 保持不变） |
| 纯三角样例的选中往返不退化 | `evidence/round6/R5_纯三角_切走前.png`→`R5_纯三角_切回后.png` |

### B. 未实测 / 未通过

| 项 | 状态 | 原因 |
|---|---|---|
| 顶点拾取的"远近手感一致" | **未实测** | 未做近远两组对比 |
| 纯三角模型的顶点/边拾取与顶点移动 | **未实测** | 本轮只回归了纯三角的面拾取 |
| 重叠几何的拾取前后关系 | **未支持** | 屏幕空间判定不带深度（见 4.0 风险） |
| 半边选中在模式往返后丢失 | **未支持** | `ElementBookmark` 只记录顶点/边/面，不记录 `const Halfedge*`；离开建模模式后该选中不再恢复（`bfd4e01`） |
| 拓扑修改后的书签解析 | **未实测** | Split / Collapse / Loop Subdivide 会改变元素下标，书签按下标解析，可能指向不同元素；R3 只覆盖了几何修改（`bfd4e01`） |
| 保存/重载四边面 | **未实现** | 属 A；方案见 `docs/save-quadmesh-plan.md` |
| BVH 在建模模式后重建 | **未实现** | 见 8.1 |

### C. 已确认限制

1. **半边拾取不再由鼠标产生**（见 4.4）。
2. `pick_element` 走 `naive_intersect` 全遍历，**未接 BVH**（`controller.cpp:406`）；BVH 作为后续优化项。
3. `HalfedgeMesh::face_degree()` 已在 `d431367` 中删除（当时已无调用点），本文件早期版本称其"可清理"的说法已过时。
4. `build/dandelion.log` 是 4096 字节分块缓冲，尾部常被截断，**不适合做逐次行为的取证依据**；本文所有结论均以面板显示与截图为准。

---

## 10. 证据索引（第三轮 T1–T6）

| 项 | 结论 | 截图 |
|---|---|---|
| T1 顶点拾取（四角） | **四角全部通过**（round5 修复后） | `evidence/round5/T1r5_顶点_左上.png`、`T1r5_顶点_右上.png`、`T1r5_顶点_右下.png`、`T1r5_顶点_左下.png` |
| T1 标定（边线正中） | 通过 | `evidence/round4/T1r_标定_底边中点.png` |
| T2 对角线不可拾取 | 通过（回归） | `evidence/round4/T2r_对角线侧下.png`、`T2r_对角线侧上.png` |
| T3-a 面移动 | 通过 | `T3_面移动_前.png`、`T3_面移动_后.png`、`evidence/round4/T3b_面移动_后.png` |
| T3-b 移动后重拾取 | 通过（本轮修复后） | `evidence/round4/T3br_移动后重拾取.png` |
| T3-c 顶点移动 | 通过 | `evidence/round4/T3c_顶点移动_前.png`、`T3c_顶点移动_后.png` |
| T3-c 边移动 | 通过 | `evidence/round4/T3c_边移动_前.png`、`T3c_边移动_后.png` |
| T4 重复进出 | 通过（需重选物体） | `T4_第1/2/3轮进出Model.png` |
| T5 纯三角 | 通过（显示 + 面拾取；顶点/边未测） | `T5_纯三角_Model线框.png`、`evidence/round4/T5r_纯三角_面拾取.png` |
| T6 混合模型 | 通过 | `T6_混合模型_显示.png`、`T6_混合模型_Model线框.png` |

全部截图位于 `evidence/round3/`、`evidence/round4/`、`evidence/round5/`。

### 10.1 GUI 测试方法与坐标推导（勘误 + 复现要求）

**坐标必须从 `info` 的客户区几何推导，且测试前必须删除 `build/imgui.ini`。**

- ImGui 把面板窗口位置持久化在 `build/imgui.ini`。上一次运行、或误拖 Tools 标题栏，都会改变面板位置，使所有硬编码的客户区坐标静默失效（本轮实测遇到过：拖动标题栏后所有点击位置整体偏移）。统一用 `tools/launch.ps1` 启动（它先删 `imgui.ini` 再拉起应用），或手工删除后再启动。
- 截图坐标 = 客户区坐标 + 客户区原点（本机 1222×956 窗口中为 `(11, 45)`）；客户区尺寸取自 `tools/gui.ps1 -Action info`。
- 元素像素位置可用与 `controller.cpp` 的 `project_to_screen` 完全相同的公式独立核算（真实 `Camera` 类 + `view_projection` + `ImGui` 显示尺寸）。四角实测值（1200×900 客户区）：

  | 角 | 世界坐标 | 计算得客户区像素 |
  |---|---|---|
  | 左下 v0 | (0,0,0) | (600.0, 450.0) |
  | 右下 v1 | (1,0,0) | (875.5, 499.1) |
  | 右上 v2 | (1,1,0) | (875.5, 253.7) |
  | 左上 v3 | (0,1,0) | (600.0, 204.6) |

**勘误（第八轮结论）**：第八轮报告"角 2（右上）未通过、疑似测试坐标有误"——**该归因被否证**。用上述公式独立核算后，四个角的实际下发坐标与计算值偏差同为 3–13 px（角 2 为 8.6 px，角 3 反而最大 13.0 px 却通过），且改用计算值重测时角 2 仍失败、而相邻 6 px 处却能选中边。真正原因是射线路径与屏幕空间路径两套判定在几像素内互相切换（代码缺陷，非方法问题），已于 `d36343e` 通过"屏幕空间优先"修复；修复后四角全部选中正确顶点（`evidence/round5/`）。

---

## 11. 变更文件清单（供 A/C 定位）

| 文件 | 角色 | 提交 |
|---|---|---|
| `src/geometry/triangulate.h` | **新增**：全组唯一的剖分函数与映射结构 | `294529d` |
| `src/geometry/mesh.hpp` | 新增 `polygons`、`face_of_triangle` | `294529d` |
| `src/geometry/mesh.cpp` | `clear()` 清 `edges`、拷贝构造补 `edges`，同步新增两个容器 | `294529d` |
| `src/scene/group.cpp` | 移除 `aiProcess_Triangulate`；支持 n 边形导入；只收集逻辑边 | `294529d` |
| `src/geometry/halfedge_mesh.cpp` | 半边网格按 n 边形构建；`sync()` 写出 `polygons`/映射；`%3 → %n` | `4f778ef` |
| `src/geometry/halfedge.h` | 新增 `triangle_to_face`、`face_order`、`face_degree`、`source_mesh` | `4f778ef` |
| `src/geometry/face.cpp` | `area_weighted_normal` 改为扇形和（n 边形安全） | `4f778ef` |
| `src/ui/controller.cpp` | 重写 `pick_element`；`select_face` 整环高亮 | `4ef7d8c` |
| `src/ui/controller.cpp` | 顶点独立容差 1.5×（E2） | `8fdfb93` |
| `src/ui/controller.cpp` | 未命中时的屏幕空间近邻回退；`find_edge_between` 返回 `nullptr`（E3） | `ae4296e` |
| `test/quad_verify.cpp` | harness 增加 `sum(n-2)==faces.size()` 与映射长度不变量 | `8fdfb93` |
| `src/geometry/halfedge.h`、`halfedge_mesh.cpp` | 删除无调用点的 `face_degree()`（E6） | `d431367` |
| `src/ui/toolbar.cpp` | 进入模型模式时置 `modified = true`，保证首帧同步 | `4ef7d8c` |
| `src/ui/toolbar.h`、`src/ui/toolbar.cpp` | 退出建模模式保留选中物体；元素选中以网格下标书签记录，重入时自动恢复（C1 方案①） | `bfd4e01` |
| `evidence/round6/` | 选中保留的 R1/R2/R3/R5 截图证据 | `f3a93e5` |
| `src/utils/ray.cpp` | `naive_intersect` / `generate_ray` 实现（**仅 headless harness 使用**，见下） | `1b2440f` |
| `CompilerFlags.cmake` | 链接选项只给 lld | `bad3940` |

> **关于 `src/utils/ray.cpp` 的重要澄清**：`CMakeLists.txt:69-71` 把 `ray.cpp`/`aabb.cpp`/`bvh.cpp` 注释掉，改链接课程预编译库 `dandelion-ray` / `dandelion-bvh`（`CMakeLists.txt:120-123`）。因此**应用二进制里的 `naive_intersect` / `generate_ray` 来自课程库，不是本仓库这份实现**。本仓库的 `ray.cpp` 只被 `test/quad_verify.cpp` 的 headless 验证程序使用。谁若想改动应用实际使用的求交行为，必须改课程库或调整 `CMakeLists.txt` 的链接方式——这一点务必让 C 知晓。

---

## 12. 需要 A / C 回复的两件事

1. **A**：确认接受"移除 `aiProcess_Triangulate`、多边形在 B 侧剖分"的导入方案；确认保存改造按第 7 节执行（保存归 A，本分支不代做）。
2. **A/C**：确认合并顺序（建议先 A 后 B），以及第 8.2 节列出的五个冲突点由谁负责合并。

---

## 13. 涉及半边构造函数与 `sync()` 的提交清单

供组长核对（本分支所有触碰半边网格构建/同步路径的提交）：

| 提交 | 触及点 | 是否修改 `sync()` / 构造函数本体 |
|---|---|---|
| `4f778ef` | `HalfedgeMesh` 构造函数按 n 边形构建；`sync()` 写出 `polygons` / `triangle_to_face` / `face_order` | **是**（两者本体均有修改） |
| `4ef7d8c` | `switch_mode` 构造半边网格后置 `modified = true` | 否（仅置标志位） |
| `bfd4e01` | `switch_mode` 在构造半边网格后**显式调用一次** `halfedge_mesh->sync()`，因为恢复书签需要 `face_order` | **否**：只触及 `sync()` 的**调用时机**，`sync()` 与 `HalfedgeMesh` 构造函数本体一行未改 |
