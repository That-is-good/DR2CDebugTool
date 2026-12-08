#ifndef GAMEDATAREADER_H
#define GAMEDATAREADER_H

#include <QObject>
#include <QString>
#include <QStringList>
#include <QList>
#include <QVector>

#include "memorymanager.h"

class MemoryManager;

// 武器池中的一项。spriteId 取自 WeaponPool[i] + 0xF4（CreateWeaponEntity 用它
// 写入实体的 0x98 字段），可直接用于精灵图预览。
struct WeaponInfo {
    qint32 index = 0;
    QString name;
    quint16 spriteId = 0;
};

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