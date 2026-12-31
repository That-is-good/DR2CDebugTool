#ifndef GAMEDATAREADER_H
#define GAMEDATAREADER_H

#include <QObject>
#include <QString>
#include <QStringList>
#include <QList>
#include <QVector>
#include <QByteArray>

#include "memorymanager.h"

class MemoryManager;

// 武器结构体（步长 0x1C4）的字段偏移。来源为 prog.exe 中原生词注册表
// （sub_4A93C0 的 98 个字段，类型标记 f=float / i=int32 / c=uint8 / h=指针）。
// 统一放在这里，禁止在其他位置散落硬编码。
namespace WeaponField {
constexpr quint32 Name              = 0x000; // char[40]
constexpr quint32 SpriteId          = 0x05C; // uint16
constexpr quint32 Cooldown          = 0x084; // float
constexpr quint32 MeleeRange        = 0x0B0; // float
constexpr quint32 MeleeExtraChance  = 0x0B8; // float
constexpr quint32 MeleeExtraHits    = 0x0FC; // uint8
constexpr quint32 WielderHandler    = 0x0F8; // uint32 自定义开火脚本指针
constexpr quint32 BulletRad         = 0x114; // float 弹丸半径（内部字段，非 DF 命名）
constexpr quint32 ShootThru         = 0x118; // float
constexpr quint32 Power             = 0x11C; // float
constexpr quint32 Knockback         = 0x124; // float
constexpr quint32 ShotKnockback     = 0x12C; // float
constexpr quint32 AmmoMax           = 0x150; // int32
constexpr quint32 Projectiles       = 0x168; // uint8
constexpr quint32 Revolver          = 0x169; // uint8
constexpr quint32 ShellCount        = 0x16A; // uint8
constexpr quint32 ShotPower         = 0x170; // float
constexpr quint32 Reload            = 0x174; // float
constexpr quint32 ShootThruScale    = 0x1A4; // float（skill_shoot_thru_scale）
constexpr quint32 BoomFactor        = 0x1AC; // float（DF 的 boom_factor）
constexpr quint32 GunSkill          = 0x166; // uint8
constexpr quint32 Targeting         = 0x167; // uint8 对僵尸启用瞄准辅助
constexpr quint32 LockDrift         = 0x16C; // float
constexpr quint32 RangeGuess        = 0x190; // float
constexpr quint32 RangeCone         = 0x194; // float
constexpr quint32 RangeAimScale     = 0x198; // float
constexpr quint32 SkillAngleRange   = 0x1A0; // float
}

// 武器池中的一项。spriteId 取自 WeaponPool[i] + 0x5C（InitWeaponThing 用它
// 写入实体 0xD8 字段），可直接用于精灵图预览。
struct WeaponInfo {
    qint32 index = 0;
    QString name;
    quint16 spriteId = 0;

    // 属性（偏移见 WeaponField）
    float power = 0.0f;              // +0x11C 近战伤害缩放
    float cooldown = 0.0f;           // +0x084 攻击冷却（秒）
    float knockback = 0.0f;          // +0x124 击退力
    quint8 meleeExtraHits = 0;       // +0x0FC 群体攻击额外目标数
    float meleeExtraChance = 0.0f;   // +0x0B8 群体攻击概率
    float meleeRange = 0.0f;         // +0x0B0 攻击范围（命中半径）
    float shotPower = 0.0f;          // +0x170 射击威力
    float shotKnockback = 0.0f;      // +0x12C 射击击退
    float shootThru = 0.0f;          // +0x118 普通穿透
    float shootThruScale = 0.0f;     // +0x1A4 线性穿透缩放（属性按 1 计）
    float reload = 0.0f;             // +0x174 换弹时间（秒）
    qint32 ammoMax = 0;              // +0x150 弹匣容量
    quint8 projectiles = 0;          // +0x168 每发弹丸数
    quint8 revolver = 0;             // +0x169 转轮发数
    quint8 shellCount = 0;           // +0x16A 每次击发弹药数
    quint32 wielderHandler = 0;      // +0x0F8 非 0 表示使用自定义开火脚本
    float bulletRad = 0.0f;          // +0x114 弹丸半径（开火时写入弹丸 +0x11C）
    float boomFactor = 0.0f;         // +0x1AC DF boom_factor

    // 瞄准/命中相关（命中是几何判定，不是随机命中率）
    quint8 gunSkill = 0;             // +0x166
    quint8 targeting = 0;            // +0x167 对僵尸启用瞄准辅助
    float lockDrift = 0.0f;          // +0x16C
    float rangeGuess = 0.0f;         // +0x190
    float rangeCone = 0.0f;          // +0x194
    float rangeAimScale = 0.0f;      // +0x198
    float skillAngleRange = 0.0f;    // +0x1A0
};

// 地图图块（Tile，步长 0x110）字段偏移。来源为 prog.exe 的 map_coord_tile
// 与 tile_layer 字段访问函数（word_get_layer_* / tile_collides）。
namespace MapTileField {
constexpr int CellSize = 0x110;
constexpr int Id = 0x00;             // uint8 图块类型 TILE_*
constexpr int LayerBase = 0x02;      // 第0层起始偏移
constexpr int LayerStride = 0x0A;    // 每层 10 字节
constexpr int LayerCount = 5;        // FLOOR/FLOORTOP/WALLSIDE/WALLTOP/FINAL
constexpr int LayerSpriteId = 0x00;  // int16 全局 spriteid（层内偏移）
constexpr int LayerOffset = 0x02;    // uint8 帧偏移，实际帧 = spriteid + 该值
constexpr int LayerOffX = 0x05;      // int8 绘制偏移X（层内偏移）
constexpr int LayerOffY = 0x06;      // int8 绘制偏移Y（层内偏移）
constexpr int LayerFlipX = 0x07;     // int8 水平翻转（层内偏移）
constexpr int LayerRot = 0x08;       // int8 旋转（层内偏移，90° * 值）
constexpr int TileShelfOverlay = 0x10D; // uint8 货架上层叠加标记
constexpr int DefTableRva = 0x63FBA0; // 图块定义表（17项，每项0x150字节）
constexpr int DefStride = 0x150;
constexpr int DefSolid = 0x118;      // int32 非0表示实心障碍
constexpr int DefCount = 17;
}

class GameDataReader : public QObject
{
    Q_OBJECT

public:
    explicit GameDataReader(MemoryManager *memMgr, QObject *parent = nullptr);

    void setModuleBase(quint64);
    void setLayout(const GameResolver::Layout &);
    void SetLength(QList<quint16>);

    // ---- 辅助 ----
    qint32 GetCurrentMapID();
    bool SetCurrentMapID(qint32);
    qint32 GetLeaderThingID();
    qint32 GetLastEntityID();

    // 游戏内置的默认脚本对象：0=cyoa 1=events(type1) 2=events(type2) 3=action
    quint32 GetDefaultScript(int index) const;

    QString GettypeName(qint8);
    QString GetsubName(qint8, qint8);

    qint32 maxThings() const { return THING_LENGTH; }
    qint32 maxCharacters() const { return CHARACTER_LENGTH;}
    quint32 characterSize() const { return CHARACTER_SIZE; }

    quint64 calcCharacterAddress(qint32) const;

    ThingData readThing(quint64 addr);
    QList<ThingData> readAllThings();
    bool writeThing(quint64, const ThingData&);
    ThingData modifyThing(quint64 addr, std::function<void(ThingData&)>);
    bool copyThing(quint64, quint64);

    // 区域元数据 (MapLayerMeta: 0x46DBC0, 每个0x34, 按mapid索引)
    MapAreaData readMapArea(qint32 mapid) const;
    QList<MapAreaData> readAllMapAreas(qint32 maxMapId) const;
    // 读取指定区域的实心障碍图块（solid 标记非0的 tile）
    QVector<MapObstacleData> readMapObstacles(const MapAreaData &meta) const;
    // 只哈希影响障碍物绘制的单元格字段，用于检测同一 cell_data 地址下的内容变化
    quint64 readMapObstacleContentHash(const MapAreaData &meta) const;

    CharacterData readCharacter(qint32) const;
    QList<CharacterData> readAllCharacters() const;
    bool writeCharacter(quint64, const CharacterData&);
    CharacterData modifyCharacter(qint32, std::function<void(CharacterData&)>);

    // ---- 本局游戏状态 ----
    MissionStateData readMissionState() const;
    quint32 readMissionStateLeaderChar() const;
    std::array<quint32, 4> readMissionStatePlayerChar() const;
    bool writeMission(const MissionStateData&);

    // ---- 武器池 ----
    QStringList readAllWeaponNames() const;
    QVector<WeaponInfo> readAllWeaponInfo() const;
    QString readWeaponName(qint32 index) const;
    qint32 maxWeapons() const { return WEAPON_LENGTH; }
    quint64 calcWeaponAddress(qint32 index) const;

    bool isAttached() const;

signals:
    void dataChanged();

private:
    bool readMapCellGrid(const MapAreaData &meta, QByteArray *grid) const;

    MemoryManager *m_memMgr;

    quint64 m_currentMapIdBase = 0;
    quint64 m_lastEntityIdBase = 0;
    quint64 m_mapLayerMetaBase = 0;
    quint32 MAP_META_SIZE = 0;

    quint64 m_thingPoolBase = 0;
    quint64 m_charPoolBase = 0;
    quint64 m_weaponPoolBase = 0;
    quint64 m_missionStateBase = 0;
    quint64 m_moduleBase = 0;
    GameResolver::Layout m_layout;

    quint32 THING_SIZE = 0;
    quint32 CHARACTER_SIZE = 0;
    quint32 WEAPON_SIZE = 0;

    quint16 THING_LENGTH = 610;
    quint16 CHARACTER_LENGTH = 255;
    quint16 WEAPON_LENGTH = 1024;
};

#endif // GAMEDATAREADER_H