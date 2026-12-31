#include <qtypes.h>

struct ThingData {
    quint16 id = 0; // 0x00

    // 0x02 类型 子类型 
    quint8 type[2];
    QString typeString;
    
    quint8 mapid = 0; // 0x04 地图ID

    quint8 walkover = 0; // 0x09 走过即触发（拾取物/武器为 1）
    quint8 layer = 0; // 0x0b 图层
    quint8 tileflags = 0; // 0x0c 地格标记

    quint8 nocollide = 0; // 0x0d 无碰撞

    quint8 nopick = 0; // 0x11 不可拾取
    // 0x12 不可见, 不绘制
    quint8 vision[2] = {0}; 

    // 0x2c 位置 速度
    float vec3d[2][3] = {0};

    // 0x58 mass, friction, bounce_friction
    float phy[3] = {0};

    quint8 glow = 0; // 0x70 发光

    quint16 spriteid; // 0xd8 精灵图ID
    qint32 amount = 0; // 0xe4 数量
    quint8 loot = 0; // 0xe8 战利品

    // 0x94 / 0x98 / 0x9c 脚本对象指针
    quint32 cyoa = 0; // 0x94
    quint32 events = 0; // 0x98
    quint32 action = 0; // 0x9c

    float rad_z = 0.0f; // 0xb4 rad.z（分配时为 16.0f，拾取物 .as-pickup 改为 2.0f）

    qint8 chassis = 0; // 0x208 载具底盘
    qint8 chassis_max = 0; // 0x209
    qint8 engine = 0; // 0x20a
    qint8 engine_max = 0; // 0x20b
    qint8 armour = 0; // 0x20c
    qint8 armour_max = 0; // 0x20d
    qint8 speed = 0; // 0x20e
    qint8 speed_max = 0; // 0x20f
    qint32 repair = 0; // 0x210
    float mpg = 0.0f; // 0x214

    //quint32 charid = 0; // 0x148 角色ID

    qint32 hitpoints = 0; // 0x254

    quint8 no_hit = 0; // 0x27a 不可被击中
    quint8 no_do_damage = 0; // 0x27b 不造成伤害

    quint32 ai_state = 0; // 0x288 AI状态

    quint64 addr = 0;
};

struct CharacterData {
    // 0x00 角色ID 该角色对应的ThingID
    quint32 id[2] = {0};

    QString name; // 0x1c 角色名
    QString perk; // 0x44 特质
    QString trait; // 0x6c 特长

    quint16 femalePet[2]; // 0x94 女性标志, 宠物
    qint32 health = 0; // 0x140 血量
    QString description; // 0x144 描述

    // 0x1BC 属性是否已知 基础属性 临时属性 附加属性
    qint8 stats[4][13] = {0};

    float speed_bonus = 0;        // 0x1F0 额外速度
    
    qint32 mod_flags[2];            // 0x1f8 状态标志 状态标志2

    // 资源
    qint32 resource[8] = {0}; // 0x288

    // 0x2ac 武器槽数量（1~3，对应 .carrying.slot_count!）
    quint8 slotCount = 3;

    // 0x2b0
    // weaponslots[槽位][内容]
    // 武器数量 武器ID 武器锁
    qint32 weaponslots[3][3] = {0};

    // 0x2DC 主事件脚本 xt（人类）
    quint32 main_events = 0;

    quint64 addr = 0;
};



struct MapAreaData {
    quint32 resource_id = 0;   // 0x00
    quint32 cell_data = 0;     // 0x04 格子数组指针
    qint32 width = 0;          // 0x08 列数
    qint32 height = 0;         // 0x0C 行数
    qint32 tile_width = 0;     // 0x10 格子宽度（像素）
    qint32 tile_height = 0;    // 0x14 格子高度（像素）
    float scale_x = 1.0f;      // 0x18 渲染缩放X
    float scale_y = 1.0f;      // 0x1C 渲染缩放Y
    qint32 pixel_width = 0;    // 0x20 = width * tile_width
    qint32 pixel_height = 0;   // 0x24 = height * tile_height
    // qint32 screen_off_x;     // 0x28
    // qint32 screen_off_y;     // 0x2C
    // void* render_callback;   // 0x30

    bool valid() const { return width > 0 && height > 0; }
};

// 地图障碍图块里的单个绘制层
struct MapObstacleLayerData {
    quint16 spriteId = 0; // 实际精灵帧编号 = 层里存的 spriteid + 层偏移字节
    qint8 offX = 0;
    qint8 offY = 0;
    quint8 flipX = 0;
    qint8 rot = 0;        // 旋转，游戏按 90° * rot 处理
    quint8 layer = 0;     // 原图层号 0..4
};

// 地图上的静态障碍图块（来自 MapArea.cell_data 的实心 tile）
struct MapObstacleData {
    qint32 tileX = 0;
    qint32 tileY = 0;
    quint8 tileId = 0;
    quint8 layerCount = 0;
    quint8 shelfOverlay = 0; // tile+0x10D，货架在 layer3 额外叠加 frame+16
    // 优先收集 WALLSIDE / WALLTOP / FINAL 中非空的层；都没有时回退地面层
    MapObstacleLayerData layers[3];
};

struct MissionStateData {
    quint32 leader_thing_id = 0;       // 0x00 当前队长物体ID
    quint32 player_thing_map[4] = {0};   // 0x08 玩家物体映射
    quint32 player_char[4] = {0}; // 0x18 当前队伍角色在角色中的顺序, 从1开始
    qint32 resource[8] = {0}; // 0x28 资源
    // 0x48
    // weaponslots[槽位][内容]
    // 武器数量 武器ID
    qint32 storage_slots[15][2] = {0}; 
    // storage_slots[15]: 3行5列, 每列[2] ID+Stack
};
