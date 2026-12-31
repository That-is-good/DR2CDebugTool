#include "gamedatareader.h"

static inline QString readFixedUtf8String(const quint8* src, int maxLen) 
{
    int len = qstrnlen(reinterpret_cast<const char*>(src), maxLen);
    return QString::fromUtf8(reinterpret_cast<const char*>(src), len);
}

// 从已读取的武器池缓冲里按结构体偏移取一个字段，越界时返回 false 并保留默认值。
template <typename T>
static bool readWeaponField(const quint8 *base, qint64 poolSize, qint64 recordOffset,
                            quint32 fieldOffset, T &out)
{
    const qint64 pos = recordOffset + static_cast<qint64>(fieldOffset);
    if (pos < 0 || pos + static_cast<qint64>(sizeof(T)) > poolSize)
        return false;
    std::memcpy(&out, base + pos, sizeof(T));
    return true;
}

GameDataReader::GameDataReader(MemoryManager *memMgr, QObject *parent)
    : QObject(parent)
    , m_memMgr(memMgr)
{
}

void GameDataReader::setModuleBase(quint64 moduleBase)
{
    m_moduleBase = moduleBase;
}

void GameDataReader::setLayout(const GameResolver::Layout &layout)
{
    m_layout = layout;
    if (!layout.valid)
        return;

    m_thingPoolBase = layout.thingPoolRva;
    m_weaponPoolBase = layout.weaponPoolRva;
    m_missionStateBase = layout.missionStateRva;
    m_charPoolBase = layout.characterPoolRva;
    m_mapLayerMetaBase = layout.mapLayerMetaRva;
    m_currentMapIdBase = layout.currentMapIdRva;
    m_lastEntityIdBase = layout.nextThingIdRva;
    THING_SIZE = layout.thingStride;
    CHARACTER_SIZE = layout.characterStride;
    MAP_META_SIZE = layout.mapMetaStride;
    WEAPON_SIZE = layout.weaponStride;
}

void GameDataReader::SetLength(QList<quint16> length){
    THING_LENGTH = length[0];
    CHARACTER_LENGTH = length[1];
    WEAPON_LENGTH = length[2];
}

quint64 GameDataReader::calcCharacterAddress(qint32 index) const
{
    if (index < 0 || index >= maxCharacters()) return 0;
    // 角色池槽0不存储角色，有效角色从槽1开始，索引0对应槽1
    return m_moduleBase + m_charPoolBase + static_cast<quint64>(index + 1) * CHARACTER_SIZE;
}

quint64 GameDataReader::calcWeaponAddress(qint32 index) const
{
    if (index < 0) return 0;
    return m_moduleBase + m_weaponPoolBase + static_cast<quint64>(index) * WEAPON_SIZE;
}

bool GameDataReader::isAttached() const
{
    return m_layout.valid && m_memMgr && m_memMgr->isAttached();
}

// ==================== 辅助 ====================
qint32 GameDataReader::GetCurrentMapID(){
    qint32 mapid;
    if (!m_memMgr->read<qint32>(m_moduleBase + m_currentMapIdBase, mapid))
    {
        mapid = -1;
    }
    return mapid;
}

bool GameDataReader::SetCurrentMapID(qint32 mapid){
    if (!m_memMgr->write<qint32>(m_moduleBase + m_currentMapIdBase, mapid))
    {
        return false;
    }
    return true;
}

qint32 GameDataReader::GetLastEntityID(){
    qint32 entityid;
    if (!m_memMgr->read<qint32>(m_moduleBase + m_lastEntityIdBase, entityid))
    {
        entityid = -1;
    }
    return entityid;
}

quint32 GameDataReader::GetDefaultScript(int index) const
{
    if (!isAttached() || index < 0 || index > 3) return 0;
    // 0xA110B4(cyoa) / 0xA110BC(events type1) / 0xA110B8(events type2) / 0xA110C0(action)
    static const quint32 rvas[4] = {0x6110B4, 0x6110BC, 0x6110B8, 0x6110C0};
    quint32 ptr = 0;
    m_memMgr->read<quint32>(m_moduleBase + rvas[index], ptr);
    return ptr;
}

qint32 GameDataReader::GetLeaderThingID(){
    qint32 entityid;
    if (!m_memMgr->read<qint32>(m_missionStateBase + 0x00, entityid))
    {
        entityid = -1;
    }
    return entityid;
}

QString GameDataReader::GettypeName(qint8 ty){
    switch (ty) {
    case 1: return tr("人类");
    case 2: return tr("僵尸");
    //case 3: return tr("物品");
    case 4: return tr("抛射物");
    default: return QString(tr("类型%1")).arg(ty);
    }
}

QString GameDataReader::GetsubName(qint8 ty, qint8 st){
    if (ty != 3) return GettypeName(ty);
    switch (st) {
    case 0: return tr("物品");
    case 1: return tr("拾取物");
    case 2: return tr("武器");
    case 3: return tr("车辆");
    case 4: return tr("特殊拾取");
    default: return QString(tr("子类型%1")).arg(st);
    }
}

// ==================== 实体 ====================
ThingData GameDataReader::readThing(quint64 addr)
{
    ThingData data;
    if (!addr || !isAttached()) return data;

    m_memMgr->read<quint16>(addr + 0x00, data.id);

    m_memMgr->readMemory(addr + 0x02, data.type, sizeof(quint8) * 2);
    
    data.typeString = GetsubName(data.type[0], data.type[1]);

    m_memMgr->read<quint8>(addr + 0x04, data.mapid);

    m_memMgr->read<quint8>(addr + 0x09, data.walkover);
    m_memMgr->read<quint8>(addr + 0x0B, data.layer);
    m_memMgr->read<quint8>(addr + 0x0C, data.tileflags);

    m_memMgr->readMemory(addr + 0x2C, data.vec3d, sizeof(float) * 6);
    m_memMgr->readMemory(addr + 0x58, data.phy, sizeof(float) * 3);

    m_memMgr->read<quint8>(addr + 0x0D, data.nocollide);
    m_memMgr->read<quint8>(addr + 0x11, data.nopick);

    m_memMgr->readMemory(addr + 0x12, data.vision, sizeof(quint8) * 2);
   
    m_memMgr->read<quint8>(addr + 0x27A, data.no_hit);
    m_memMgr->read<quint8>(addr + 0x27B, data.no_do_damage);
    m_memMgr->read<float>(addr + 0xB4, data.rad_z);
    m_memMgr->read<quint32>(addr + 0x94, data.cyoa);
    m_memMgr->read<quint32>(addr + 0x98, data.events);
    m_memMgr->read<quint32>(addr + 0x9C, data.action);
    m_memMgr->read<quint8>(addr + 0x70, data.glow);
    //m_memMgr->read<quint32>(addr + 0x148, data.charid);
    m_memMgr->read<quint16>(addr + 0xD8, data.spriteid);
    m_memMgr->read<qint32>(addr + 0x254, data.hitpoints);
    m_memMgr->read<quint32>(addr + 0x288, data.ai_state);
    m_memMgr->read<qint32>(addr + 0xE4, data.amount);
    m_memMgr->read<quint8>(addr + 0xE8, data.loot);
    m_memMgr->read<qint8>(addr + 0x208, data.chassis);
    m_memMgr->read<qint8>(addr + 0x209, data.chassis_max);
    m_memMgr->read<qint8>(addr + 0x20A, data.engine);
    m_memMgr->read<qint8>(addr + 0x20B, data.engine_max);
    m_memMgr->read<qint8>(addr + 0x20C, data.armour);
    m_memMgr->read<qint8>(addr + 0x20D, data.armour_max);
    m_memMgr->read<qint8>(addr + 0x20E, data.speed);
    m_memMgr->read<qint8>(addr + 0x20F, data.speed_max);
    m_memMgr->read<qint32>(addr + 0x210, data.repair);
    m_memMgr->read<float>(addr + 0x214, data.mpg);

    data.addr = addr;

    return data;
}

QList<ThingData> GameDataReader::readAllThings()
{
    QList<ThingData> list;
    if (!isAttached() || !m_moduleBase) return list;
    list.reserve(maxThings());

    qint64 poolSize = static_cast<qint64>(maxThings()) * THING_SIZE;
    QByteArray pool(poolSize, '\0');
    if (!m_memMgr->readMemory(m_moduleBase + m_thingPoolBase, pool.data(), poolSize)) {
        for (qint32 i = 0; i < maxThings(); ++i)
            list.append(readThing(m_moduleBase + m_thingPoolBase + static_cast<quint64>(i) * THING_SIZE));
        return list;
    }

    const quint8 *base = reinterpret_cast<const quint8*>(pool.constData());
    for (qint32 i = 0; i < maxThings(); ++i) {
        const quint8 *p = base + static_cast<qint64>(i) * THING_SIZE;
        ThingData data;

        memcpy(&data.id, p + 0x00, sizeof(quint16));
        memcpy(data.type, p + 0x02, sizeof(quint8) * 2);   // type, subtype
        data.typeString = GetsubName(data.type[0], data.type[1]);
        data.mapid = p[0x04];
        data.walkover = p[0x09];
        data.layer = p[0x0B];
        data.tileflags = p[0x0C];
        memcpy(data.vec3d, p + 0x2C, sizeof(float) * 6);    // pos + vel
        memcpy(data.phy, p + 0x58, sizeof(float) * 3);      // mass, friction, bounce
        data.nocollide = p[0x0D];
        data.nopick = p[0x11];
        memcpy(data.vision, p + 0x12, sizeof(quint8) * 2);  // unseen, invisible
        data.no_hit = p[0x27A];
        data.no_do_damage = p[0x27B];
        memcpy(&data.rad_z, p + 0xB4, sizeof(float));
        memcpy(&data.cyoa, p + 0x94, sizeof(quint32));
        memcpy(&data.events, p + 0x98, sizeof(quint32));
        memcpy(&data.action, p + 0x9C, sizeof(quint32));
        data.glow = p[0x70];
        //memcpy(&data.charid, p + 0x148, sizeof(quint32));
        memcpy(&data.spriteid, p + 0xD8, sizeof(quint16));
        memcpy(&data.hitpoints, p + 0x254, sizeof(qint32));
        memcpy(&data.ai_state, p + 0x288, sizeof(quint32));
        memcpy(&data.amount, p + 0xE4, sizeof(qint32));
        data.loot = p[0xE8];
        data.chassis = static_cast<qint8>(p[0x208]);
        data.chassis_max = static_cast<qint8>(p[0x209]);
        data.engine = static_cast<qint8>(p[0x20A]);
        data.engine_max = static_cast<qint8>(p[0x20B]);
        data.armour = static_cast<qint8>(p[0x20C]);
        data.armour_max = static_cast<qint8>(p[0x20D]);
        data.speed = static_cast<qint8>(p[0x20E]);
        data.speed_max = static_cast<qint8>(p[0x20F]);
        memcpy(&data.repair, p + 0x210, sizeof(qint32));
        memcpy(&data.mpg, p + 0x214, sizeof(float));

        data.addr = m_moduleBase + m_thingPoolBase + static_cast<quint64>(i) * THING_SIZE;

        list.append(data);
    }
    return list;
}

bool GameDataReader::writeThing(quint64 addr, const ThingData &data)
{
    if (!addr || !isAttached()) return false;

    bool ok = true;

    // 写入subtype：编辑时把普通物件改成拾取物需要它
    ok &= m_memMgr->write<quint8>(addr + 0x03, data.type[1]);
    ok &= m_memMgr->write<quint8>(addr + 0x04, data.mapid);

    ok &= m_memMgr->write<quint8>(addr + 0x09, data.walkover);
    ok &= m_memMgr->write<quint8>(addr + 0x0B, data.layer);
    ok &= m_memMgr->write<quint8>(addr + 0x0C, data.tileflags);

    ok &= m_memMgr->writeMemory(addr + 0x2C, data.vec3d, sizeof(float) * 6);
    ok &= m_memMgr->writeMemory(addr + 0x58, data.phy, sizeof(float) * 3);

    ok &= m_memMgr->write<quint8>(addr + 0x0D, data.nocollide);
    ok &= m_memMgr->write<quint8>(addr + 0x11, data.nopick);
    
    ok &= m_memMgr->writeMemory(addr + 0x12, data.vision, sizeof(quint8) * 2);

    ok &= m_memMgr->write<quint8>(addr + 0x27A, data.no_hit);
    ok &= m_memMgr->write<quint8>(addr + 0x27B, data.no_do_damage);
    ok &= m_memMgr->write<float>(addr + 0xB4, data.rad_z);
    ok &= m_memMgr->write<quint32>(addr + 0x94, data.cyoa);
    ok &= m_memMgr->write<quint32>(addr + 0x98, data.events);
    ok &= m_memMgr->write<quint32>(addr + 0x9C, data.action);
    ok &= m_memMgr->write<quint8>(addr + 0x70, data.glow);
    //ok &= m_memMgr->write<quint32>(addr + 0x148, data.charid);
    ok &= m_memMgr->write<quint16>(addr + 0xD8, data.spriteid);
    ok &= m_memMgr->write<qint32>(addr + 0x254, data.hitpoints);
    ok &= m_memMgr->write<quint32>(addr + 0x288, data.ai_state);
    if (data.type[0] == 3 && data.type[1] == 1) {
        ok &= m_memMgr->write<qint32>(addr + 0xE4, data.amount);
        ok &= m_memMgr->write<quint8>(addr + 0xE8, data.loot);

        // 与游戏 spawnloot / .as-pickup(0x4A4F20) 保持一致：
        // 只写 amount/loot 的话物品仍会被当成普通物件，无法捡起。
        ok &= m_memMgr->write<quint8>(addr + 0x09, 1);    // walkover
        ok &= m_memMgr->write<quint8>(addr + 0x11, 0);    // nopick
        ok &= m_memMgr->write<quint8>(addr + 0x27A, 1);   // no_hit
        ok &= m_memMgr->write<quint8>(addr + 0x27B, 1);   // no_do_damage
        ok &= m_memMgr->write<float>(addr + 0x58, 0.1f);  // mass
        ok &= m_memMgr->write<float>(addr + 0xB4, 2.0f);
    } else if (data.type[0] == 3 && data.type[1] == 3) {
        ok &= m_memMgr->write<qint8>(addr + 0x208, data.chassis);
        ok &= m_memMgr->write<qint8>(addr + 0x209, data.chassis_max);
        ok &= m_memMgr->write<qint8>(addr + 0x20A, data.engine);
        ok &= m_memMgr->write<qint8>(addr + 0x20B, data.engine_max);
        ok &= m_memMgr->write<qint8>(addr + 0x20C, data.armour);
        ok &= m_memMgr->write<qint8>(addr + 0x20D, data.armour_max);
        ok &= m_memMgr->write<qint8>(addr + 0x20E, data.speed);
        ok &= m_memMgr->write<qint8>(addr + 0x20F, data.speed_max);
        ok &= m_memMgr->write<qint32>(addr + 0x210, data.repair);
        ok &= m_memMgr->write<float>(addr + 0x214, data.mpg);
    }

    return ok;
}

ThingData GameDataReader::modifyThing(quint64 addr, std::function<void(ThingData&)> modifier)
{
    ThingData data = readThing(addr);
    modifier(data);
    writeThing(addr, data);
    return data;
}

bool GameDataReader::copyThing(quint64 srcAddr, quint64 dstAddr){
    if (srcAddr == 0 || dstAddr == 0) return false;

    if (!srcAddr || !dstAddr || !isAttached()) return false;

    const quint16 offset = 0x02;
    QByteArray buffer(THING_SIZE - offset, '\0');
    if (!m_memMgr->readMemory(srcAddr + offset, buffer.data(), THING_SIZE - offset)) {
        return false;
    }

    if (!m_memMgr->writeMemory(dstAddr + offset, buffer.constData(), THING_SIZE - offset)) {
        return false;
    }

    return true;
}

// ==================== 区域元数据 ====================
MapAreaData GameDataReader::readMapArea(qint32 mapid) const
{
    MapAreaData data;
    if (!isAttached() || !m_moduleBase || mapid < 0) return data;

    quint64 addr = m_moduleBase + m_mapLayerMetaBase + static_cast<quint64>(mapid) * MAP_META_SIZE;

    m_memMgr->read<quint32>(addr + 0x00, data.resource_id);
    m_memMgr->read<quint32>(addr + 0x04, data.cell_data);
    m_memMgr->read<qint32>(addr + 0x08, data.width);
    m_memMgr->read<qint32>(addr + 0x0C, data.height);
    m_memMgr->read<qint32>(addr + 0x10, data.tile_width);
    m_memMgr->read<qint32>(addr + 0x14, data.tile_height);
    m_memMgr->read<float>(addr + 0x18, data.scale_x);
    m_memMgr->read<float>(addr + 0x1C, data.scale_y);
    m_memMgr->read<qint32>(addr + 0x20, data.pixel_width);
    m_memMgr->read<qint32>(addr + 0x24, data.pixel_height);

    return data;
}

QList<MapAreaData> GameDataReader::readAllMapAreas(qint32 maxMapId) const
{
    QList<MapAreaData> list;
    if (!isAttached() || !m_moduleBase) return list;

    const int count = maxMapId + 1;
    list.reserve(count);

    qint64 total = static_cast<qint64>(count) * MAP_META_SIZE;
    QByteArray pool(total, '\0');
    bool batchOk = m_memMgr->readMemory(m_moduleBase + m_mapLayerMetaBase, pool.data(), total);

    for (int i = 0; i < count; ++i) {
        MapAreaData data;
        if (batchOk) {
            const quint8 *p = reinterpret_cast<const quint8*>(pool.constData()) + static_cast<qint64>(i) * MAP_META_SIZE;
            memcpy(&data.resource_id, p + 0x00, sizeof(quint32));
            memcpy(&data.cell_data, p + 0x04, sizeof(quint32));
            memcpy(&data.width, p + 0x08, sizeof(qint32));
            memcpy(&data.height, p + 0x0C, sizeof(qint32));
            memcpy(&data.tile_width, p + 0x10, sizeof(qint32));
            memcpy(&data.tile_height, p + 0x14, sizeof(qint32));
            memcpy(&data.scale_x, p + 0x18, sizeof(float));
            memcpy(&data.scale_y, p + 0x1C, sizeof(float));
            memcpy(&data.pixel_width, p + 0x20, sizeof(qint32));
            memcpy(&data.pixel_height, p + 0x24, sizeof(qint32));
        } else {
            data = readMapArea(i);
        }
        list.append(data);
    }
    return list;
}

bool GameDataReader::readMapCellGrid(const MapAreaData &meta, QByteArray *grid) const
{
    if (!isAttached() || !m_moduleBase || !meta.valid() || meta.cell_data == 0)
        return false;
    const qint64 cellCount = static_cast<qint64>(meta.width) * meta.height;
    if (cellCount <= 0 || cellCount > 60000)
        return false;
    const qint64 totalBytes = cellCount * MapTileField::CellSize;
    if (totalBytes > 16 * 1024 * 1024)
        return false;
    grid->resize(static_cast<int>(totalBytes));
    return m_memMgr->readMemory(meta.cell_data, grid->data(), static_cast<quint64>(totalBytes));
}

quint64 GameDataReader::readMapObstacleContentHash(const MapAreaData &meta) const
{
    QByteArray grid;
    if (!readMapCellGrid(meta, &grid))
        return 0;
    // 只哈希影响障碍物绘制的字段（tileId、货架叠加标记、5 层的 spriteId/层偏移/翻转/旋转），
    // 避免单元格内与绘制无关的运行期字节变化导致无谓重建。
    quint64 hash = 1469598103934665603ULL; // FNV-1a 64
    auto mix = [&hash](quint8 byte) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    };
    const int cols = meta.width;
    const int rows = meta.height;
    const quint8 *base = reinterpret_cast<const quint8*>(grid.constData());
    for (qint32 y = 0; y < rows; ++y) {
        for (qint32 x = 0; x < cols; ++x) {
            const quint8 *cell = base + (static_cast<qint64>(y) * cols + x) * MapTileField::CellSize;
            mix(cell[MapTileField::Id]);
            mix(cell[MapTileField::TileShelfOverlay]);
            for (int layer = 0; layer < MapTileField::LayerCount; ++layer) {
                const quint8 *lp = cell + MapTileField::LayerBase
                    + layer * MapTileField::LayerStride;
                mix(lp[MapTileField::LayerSpriteId]);
                mix(lp[MapTileField::LayerSpriteId + 1]);
                mix(lp[MapTileField::LayerOffset]);
                mix(lp[MapTileField::LayerOffX]);
                mix(lp[MapTileField::LayerOffY]);
                mix(lp[MapTileField::LayerFlipX]);
                mix(lp[MapTileField::LayerRot]);
            }
        }
    }
    return hash;
}

QVector<MapObstacleData> GameDataReader::readMapObstacles(const MapAreaData &meta) const
{
    QVector<MapObstacleData> result;
    if (!isAttached() || !m_moduleBase || !meta.valid() || meta.cell_data == 0)
        return result;

    // 图块定义表里 solid 字段非 0 的类型就是实心障碍（tile_collides 的默认实现）
    bool solid[MapTileField::DefCount] = {};
    bool tableValid = false;
    QByteArray defs(MapTileField::DefCount * MapTileField::DefStride, '\0');
    if (m_memMgr->readMemory(m_moduleBase + MapTileField::DefTableRva,
                             defs.data(), static_cast<quint64>(defs.size()))) {
        const quint8 *p = reinterpret_cast<const quint8*>(defs.constData());
        for (int i = 0; i < MapTileField::DefCount; ++i) {
            qint32 v = 0;
            memcpy(&v, p + i * MapTileField::DefStride + MapTileField::DefSolid, sizeof(v));
            solid[i] = (v != 0);
        }
        // 已知的墙体/可挡人地面/残骸必须为实心，用来确认定义表读取有效
        tableValid = solid[8] || solid[9] || solid[11];
    }
    if (!tableValid) {
        // 定义表读取异常时退回已知实心图块类型（BLOCK/BLOCK_FLOOR/DEEP_WATER/WRECKAGE/SHELF）
        solid[8] = solid[9] = solid[10] = solid[11] = solid[12] = true;
    }

    QByteArray grid;
    if (!readMapCellGrid(meta, &grid))
        return result;

    // 障碍绘制层顺序：墙体侧面(2) → 墙顶(3) → 最上层(4)；地面层(0/1)不参与
    const quint8 *base = reinterpret_cast<const quint8*>(grid.constData());
    result.reserve(64);
    for (qint32 y = 0; y < meta.height; ++y) {
        for (qint32 x = 0; x < meta.width; ++x) {
            const quint8 *cell = base
                + (static_cast<qint64>(y) * meta.width + x) * MapTileField::CellSize;
            const quint8 id = cell[MapTileField::Id];
            if (id >= MapTileField::DefCount || !solid[id])
                continue;

            MapObstacleData ob;
            ob.tileX = x;
            ob.tileY = y;
            ob.tileId = id;
            ob.shelfOverlay = cell[MapTileField::TileShelfOverlay];
            auto readLayer = [&](int layer) {
                const quint8 *lp = cell + MapTileField::LayerBase
                    + layer * MapTileField::LayerStride;
                quint16 sid = 0;
                memcpy(&sid, lp + MapTileField::LayerSpriteId, sizeof(sid));
                if (sid == 0 || sid == 0xFFFF)
                    return;
                // 游戏绘制时用的是 spriteid + 层偏移字节，而不是 spriteid 本身
                const quint32 actual = static_cast<quint32>(sid)
                    + static_cast<quint32>(lp[MapTileField::LayerOffset]);
                MapObstacleLayerData &out = ob.layers[ob.layerCount++];
                out.spriteId = static_cast<quint16>(qMin<quint32>(actual, 0xFFFFu));
                out.offX = static_cast<qint8>(lp[MapTileField::LayerOffX]);
                out.offY = static_cast<qint8>(lp[MapTileField::LayerOffY]);
                out.flipX = lp[MapTileField::LayerFlipX] ? 1 : 0;
                out.rot = static_cast<qint8>(lp[MapTileField::LayerRot]);
                out.layer = static_cast<quint8>(layer);
            };
            for (int layer = 2; layer <= 4 && ob.layerCount < 3; ++layer)
                readLayer(layer);
            // 有些实心图块（如 BLOCK_FLOOR）只有地面层图形，没有上层时回退到地面层
            if (ob.layerCount == 0) {
                for (int layer = 0; layer <= 1 && ob.layerCount < 3; ++layer)
                    readLayer(layer);
            }
            result.append(ob);
        }
    }
    return result;
}

// ==================== 角色 ====================
CharacterData GameDataReader::readCharacter(qint32 index) const
{
    CharacterData data;
    quint64 addr = calcCharacterAddress(index);
    if (!addr || !isAttached()) return data;

    m_memMgr->readMemory(addr + 0x00, data.id, sizeof(quint32) * 2);

    data.name = m_memMgr->readString(addr + 0x1C, 40);
    data.perk = m_memMgr->readString(addr + 0x44, 40);
    data.trait = m_memMgr->readString(addr + 0x6C, 40);

    m_memMgr->readMemory(addr + 0x94, data.femalePet, sizeof(quint16) * 2);

    m_memMgr->read<qint32>(addr + 0x140, data.health);
    data.description = m_memMgr->readString(addr + 0x144, 120);

    // 批量读取属性块
    m_memMgr->readMemory(addr + 0x1BC, data.stats, sizeof(qint8) * 52);

    m_memMgr->read<float>(addr + 0x1F0, data.speed_bonus);

    m_memMgr->readMemory(addr + 0x1F8, data.mod_flags, sizeof(qint32) * 2);
    m_memMgr->readMemory(addr + 0x288, data.resource, sizeof(qint32) * 8);
    m_memMgr->read<quint8>(addr + 0x2AC, data.slotCount);
    m_memMgr->readMemory(addr + 0x2B0, data.weaponslots, sizeof(qint32) * 9);
    m_memMgr->read<quint32>(addr + 0x2DC, data.main_events);

    data.addr = addr;

    return data;
}

QList<CharacterData> GameDataReader::readAllCharacters() const
{
    QList<CharacterData> list;
    if (!isAttached() || !m_moduleBase) return list;
    list.reserve(maxCharacters());

    qint64 poolTotal = static_cast<qint64>(maxCharacters() + 1) * CHARACTER_SIZE;
    QByteArray pool(poolTotal, '\0');
    if (!m_memMgr->readMemory(m_moduleBase + m_charPoolBase, pool.data(), poolTotal)) {
        for (qint32 i = 0; i < maxCharacters(); ++i)
            list.append(readCharacter(i));
        return list;
    }

    const quint8 *base = reinterpret_cast<const quint8*>(pool.constData());
    const quint64 poolBase = m_moduleBase + m_charPoolBase;

    // 跳过槽0，从槽1开始读取，共 maxCharacters() 个有效角色
    for (qint32 i = 0; i < maxCharacters(); ++i) {
        const quint8 *p = base + static_cast<qint64>(i + 1) * CHARACTER_SIZE;
        CharacterData data;

        memcpy(data.id, p + 0x00, sizeof(quint32) * 2);

        data.name = readFixedUtf8String(p + 0x1C, 40);
        data.perk = readFixedUtf8String(p + 0x44, 40);
        data.trait = readFixedUtf8String(p + 0x6C, 40);

        memcpy(data.femalePet, p + 0x94, sizeof(quint16) * 2);
        memcpy(&data.health, p + 0x140, sizeof(qint32));

        data.description = readFixedUtf8String(p + 0x144, 120);

        memcpy(data.stats, p + 0x1BC, sizeof(qint8) * 52);
        memcpy(&data.speed_bonus, p + 0x1F0, sizeof(float));
        memcpy(data.mod_flags, p + 0x1F8, sizeof(qint32) * 2);
        memcpy(data.resource, p + 0x288, sizeof(qint32) * 8);
        data.slotCount = p[0x2AC];
        memcpy(data.weaponslots, p + 0x2B0, sizeof(qint32) * 9);
        memcpy(&data.main_events, p + 0x2DC, sizeof(quint32));

        data.addr = poolBase + static_cast<quint64>(i + 1) * CHARACTER_SIZE;

        list.append(data);
    }
    return list;
}

bool GameDataReader::writeCharacter(quint64 addr, const CharacterData &data)
{
    if (!addr || !isAttached()) return false;

    bool ok = true;

    ok &= m_memMgr->writeMemory(addr + 0x00, data.id, sizeof(quint32) * 2);

    ok &= m_memMgr->writeString(addr + 0x1C, data.name, 40);
    ok &= m_memMgr->writeString(addr + 0x44, data.perk, 40);
    ok &= m_memMgr->writeString(addr + 0x6C, data.trait, 40);

    ok &= m_memMgr->writeMemory(addr + 0x94, data.femalePet, sizeof(quint16) * 2);

    ok &= m_memMgr->write<qint32>(addr + 0x140, data.health);

    ok &= m_memMgr->writeString(addr + 0x144, data.description, 120);

    ok &= m_memMgr->writeMemory(addr + 0x1BC, data.stats, sizeof(qint8) * 52);

    ok &= m_memMgr->write<float>(addr + 0x1F0, data.speed_bonus);

    ok &= m_memMgr->writeMemory(addr + 0x1F8, data.mod_flags, sizeof(qint32) * 2);
    ok &= m_memMgr->writeMemory(addr + 0x288, data.resource, sizeof(qint32) * 8);
    ok &= m_memMgr->write<quint8>(addr + 0x2AC, data.slotCount);
    ok &= m_memMgr->writeMemory(addr + 0x2B0, data.weaponslots, sizeof(qint32) * 9);
    ok &= m_memMgr->write<quint32>(addr + 0x2DC, data.main_events);

    return ok;
}

CharacterData GameDataReader::modifyCharacter(qint32 index, std::function<void(CharacterData&)> modifier)
{
    CharacterData data = readCharacter(index);
    modifier(data);
    writeCharacter(data.addr, data);
    return data;
}

// ==================== 本局游戏状态 ====================
MissionStateData GameDataReader::readMissionState() const
{
    MissionStateData data;
    if (!isAttached() || !m_moduleBase) return data;

    quint64 addr = m_moduleBase + m_missionStateBase;
    m_memMgr->readMemory(addr + 0x18, data.player_char, sizeof(qint32) * 4);
    m_memMgr->readMemory(addr + 0x28, data.resource, sizeof(qint32) * 8);
    m_memMgr->readMemory(addr + 0x48, data.storage_slots, sizeof(qint32) * 30);
    return data;
}

quint32 GameDataReader::readMissionStateLeaderChar() const
{
    quint32 leader_thing_id = 0;
    if (!isAttached() || !m_moduleBase) return leader_thing_id;

    quint64 addr = m_moduleBase + m_missionStateBase;
    m_memMgr->read<quint32>(addr + 0x00, leader_thing_id);
    return leader_thing_id;
}

std::array<quint32, 4> GameDataReader::readMissionStatePlayerChar() const
{
    std::array<quint32, 4> player_char{};
    if (!isAttached() || !m_moduleBase) return player_char;

    quint64 addr = m_moduleBase + m_missionStateBase;
    m_memMgr->readMemory(addr + 0x18, player_char.data(), sizeof(qint32) * 4);
    return player_char;
}

bool GameDataReader::writeMission(const MissionStateData &data)
{
    if (!isAttached() || !m_moduleBase) return false;

    quint64 addr = m_moduleBase + m_missionStateBase;
    bool ok = true;
    
    ok &= m_memMgr->writeMemory(addr + 0x28, data.resource, sizeof(qint32) * 8);
    ok &= m_memMgr->writeMemory(addr + 0x48, data.storage_slots, sizeof(qint32) * 30);
    
    return ok;
}

// ==================== 武器池 ====================
QString GameDataReader::readWeaponName(qint32 index) const
{
    quint64 addr = calcWeaponAddress(index);
    if (!addr || !isAttached()) return QString();
    return m_memMgr->readString(addr, 40);
}

QVector<WeaponInfo> GameDataReader::readAllWeaponInfo() const
{
    QVector<WeaponInfo> result;
    if (!isAttached() || !m_moduleBase || WEAPON_SIZE == 0) return result;

    const qint64 poolSize = static_cast<qint64>(maxWeapons()) * WEAPON_SIZE;
    QByteArray pool(poolSize, '\0');
    if (!m_memMgr->readMemory(m_moduleBase + m_weaponPoolBase, pool.data(), poolSize))
        return result;

    const quint8 *base = reinterpret_cast<const quint8*>(pool.constData());
    for (qint32 i = 0; i < maxWeapons(); ++i) {
        const qint64 record = static_cast<qint64>(i) * WEAPON_SIZE;
        const char *namePtr = reinterpret_cast<const char*>(base + record + WeaponField::Name);
        const qint64 len = qstrnlen(namePtr, 40);
        if (len == 0) continue;
        const QString name = QString::fromUtf8(namePtr, static_cast<qint32>(len));
        if (name == "UNDEFINED") continue;

        WeaponInfo info;
        info.index = i;
        info.name = name;
        // 精灵 ID 在 +0x5C；+0xF4 是 melee_thrown_handler 函数指针，不能当精灵用
        readWeaponField(base, poolSize, record, WeaponField::SpriteId, info.spriteId);
        readWeaponField(base, poolSize, record, WeaponField::Power, info.power);
        readWeaponField(base, poolSize, record, WeaponField::Cooldown, info.cooldown);
        readWeaponField(base, poolSize, record, WeaponField::Knockback, info.knockback);
        readWeaponField(base, poolSize, record, WeaponField::MeleeExtraHits, info.meleeExtraHits);
        readWeaponField(base, poolSize, record, WeaponField::MeleeExtraChance, info.meleeExtraChance);
        readWeaponField(base, poolSize, record, WeaponField::MeleeRange, info.meleeRange);
        readWeaponField(base, poolSize, record, WeaponField::ShotPower, info.shotPower);
        readWeaponField(base, poolSize, record, WeaponField::ShotKnockback, info.shotKnockback);
        readWeaponField(base, poolSize, record, WeaponField::ShootThru, info.shootThru);
        readWeaponField(base, poolSize, record, WeaponField::ShootThruScale, info.shootThruScale);
        readWeaponField(base, poolSize, record, WeaponField::Reload, info.reload);
        readWeaponField(base, poolSize, record, WeaponField::AmmoMax, info.ammoMax);
        readWeaponField(base, poolSize, record, WeaponField::Projectiles, info.projectiles);
        readWeaponField(base, poolSize, record, WeaponField::Revolver, info.revolver);
        readWeaponField(base, poolSize, record, WeaponField::ShellCount, info.shellCount);
        readWeaponField(base, poolSize, record, WeaponField::WielderHandler, info.wielderHandler);
        readWeaponField(base, poolSize, record, WeaponField::BulletRad, info.bulletRad);
        readWeaponField(base, poolSize, record, WeaponField::BoomFactor, info.boomFactor);
        readWeaponField(base, poolSize, record, WeaponField::GunSkill, info.gunSkill);
        readWeaponField(base, poolSize, record, WeaponField::Targeting, info.targeting);
        readWeaponField(base, poolSize, record, WeaponField::LockDrift, info.lockDrift);
        readWeaponField(base, poolSize, record, WeaponField::RangeGuess, info.rangeGuess);
        readWeaponField(base, poolSize, record, WeaponField::RangeCone, info.rangeCone);
        readWeaponField(base, poolSize, record, WeaponField::RangeAimScale, info.rangeAimScale);
        readWeaponField(base, poolSize, record, WeaponField::SkillAngleRange, info.skillAngleRange);
        result.append(info);
    }
    return result;
}

QStringList GameDataReader::readAllWeaponNames() const
{
    QStringList names;
    if (!isAttached() || !m_moduleBase) return names;
    names.reserve(maxWeapons());

    // 一次批量读取整个武器池（0x401 * 0x1C4 ≈ 452KB），然后在本地解析
    // 只读取每个 weapon 结构体的 name[40] 部分，但这里批量读整个池再解析
    qint64 poolSize = static_cast<qint64>(maxWeapons()) * WEAPON_SIZE;
    QByteArray pool(poolSize, '\0');
    if (!m_memMgr->readMemory(m_moduleBase + m_weaponPoolBase, pool.data(), poolSize)) {
        // 批量失败，回退逐条
        for (qint32 i = 0; i < maxWeapons(); ++i) {
            QString name = readWeaponName(i);
            if (name == "UNDEFINED")
                break;
            names.append(name);
        }
        return names;
    }

    const quint8 *base = reinterpret_cast<const quint8*>(pool.constData());
    for (qint32 i = 0; i < maxWeapons(); ++i) {
        const char *namePtr = reinterpret_cast<const char*>(base + static_cast<qint64>(i) * WEAPON_SIZE);
        // 寻找空终止符，最多40字节
        qint64 len = qstrnlen(namePtr, 40);
        if (len == 0) break; // name 为空，后续武器未定义
        QString name = QString::fromUtf8(namePtr, static_cast<qint32>(len));
        if (name == "UNDEFINED")
            return names;
        names.append(name);
    }
    return names;
}
