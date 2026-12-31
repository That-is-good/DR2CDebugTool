#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QTimer>
#include <QList>
#include <QVector>
#include <QHash>
#include <QStringList>
#include <QModelIndex>
#include <QTableView>
#include <QStandardItemModel>
#include <QHeaderView>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QLineEdit>
#include <QApplication>
#include <QMessageBox>
#include <QHBoxLayout>
#include <QWidget>
#include <QScrollBar>
#include <QCoreApplication>
#include <QDir>
#include <QMenu>
#include <QBrush>
#include <QColor>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QPixmap>
#include <QPointF>
#include <QSet>
#include <QGraphicsItemGroup>
class QGraphicsPixmapItem;
class QGraphicsEllipseItem;
class QGraphicsRectItem;
class QGraphicsItem;
class QGraphicsItemGroup;
class GameOverlay;

#include "Setting/addrsetting.h"
#include "Memory/gamedatareader.h"
#include "Memory/memorymanager.h"
#include "Spawn/spriteatlas.h"
#include "Spawn/spawndialog.h"
#include "Delegates/spinboxdelegate.h"
#include "WeaponDialog/weapondialog.h"
#include "Script/dfwordindex.h"

namespace Ui { class MainWindow; }

class MemoryManager;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    // 设置 / 进程
    void onSetting();
    void onRefreshProcess();
    void onAttachProcess();
    void onFilterProcessChanged(const QString &text);

    // 角色 - 合并槽
    void onCharacterSelected(int index);
    void onCharacterEditChanged();
    void onCharacterSpinBoxChanged();
    void onCharacterCheckBoxToggled();
    void onCharacterStatChanged(const QModelIndex &topLeft, const QModelIndex &bottomRight);
    void onCharacterResourceChanged(const QModelIndex &topLeft, const QModelIndex &bottomRight);
    void onCharacterWeaponChanged(const QModelIndex &topLeft, const QModelIndex &bottomRight);
    void onCharacterSetMainEvents();
    void onSlotCountChanged(int count);
    void onExportData();

    // 实体 - 过滤 / 模式
    void onEntityAreaFilterChanged(int index);
    void onEntityModeChanged();

    // 实体操作
    void onEntityMenu(const QPoint &);
    void onEditEntityPosition(const QList<quint64>&);
    void onEditEntityVelocity(const QList<quint64>&);
    void onEditEntityPhysics(const QList<quint64>&);
    void onEditEntityOther(const QList<quint64>&);
    void onTeleportToTarget(const QList<quint64>&);
    void onSwapEntityPositions(const QList<quint64>&);
    void onDestoryEntity(const QList<quint64>&);
    quint64 onSpawnEntity(uint);
    void onCloneEntity(const QList<quint64>&);
    void onSetAsPlayerEntity(quint64);

    // 全局
    void onMissionChanged();
    void onCmdSend();

    // 定时刷新
    void onRefreshTimer();
    void onRefreshTimerChara();
    void onRefreshTimerEntity();
    void onRefreshTimerMission();

    // 武器按钮
    void onWeaponButtonClicked(int charIndex, int slot);
    void onStorageWeaponClicked(int slotIndex);

private:
    void setupUI();
    void setupConnections();
    void setupEntityView();
    void setupCharacterStatTable();
    void setupCharacterResourceTable();
    void setupCharacterWeaponTable();
    void setupMissionResourceTable();
    void setupMissionWeaponTable();

    void setBase();
    void refreshAll();
    void refreshProcessList();
    void refreshCharacterData(int charIndex);
    void refreshEntityView();
    void rebuildEntityBackground(const QList<int> &regions,
                                 const QHash<int, QSizeF> &sizes,
                                 const QSet<int> &inactiveRegions);
    void ensureEntityItems(int poolSize);

    // 辅助
    void setControlsEnabled(bool enabled);
    int selectedCharacterIndex() const;

    // 脚本控制台
    void consoleAppend(const QString &text, bool error = false);
    void consoleEnsureWords();
    void consoleHelp(const QString &keyword);
    void consoleComplete();
    void consoleHistoryStep(int step);
    bool consoleRunBuiltin(const QString &line);

    // 实体以内存地址为唯一标识
    quint64 selectedEntityAddr() const;          // 当前选中实体地址
    QList<quint64> selectedEntityAddrs() const;  // 所有选中实体地址
    ThingData *thingByAddr(quint64 addr);        // 地址 → m_thingCache 实体
    void applyEntityFlagsToAddrs(const QList<quint64> &addrs, bool set, quint8 flag);
    int regionContainingScenePos(const QPointF &scenePos) const;
    int regionFromScenePos(const QPointF &scenePos) const;
    QPointF clampEntityPos(const QGraphicsItem *item, const QPointF &scenePos, int region) const;
    void updateEntityMarkerPositions();
    void moveEntityToScenePos(quint64 addr, const QPointF &scenePos);
    void openSpawnDialog(const QPointF &scenePos);
    void spawnFromRequest(const SpawnRequest &request, const QPointF &scenePos);
    // 把模板人类的整个角色结构原始复制到新角色的槽位，再修正角色与实体的绑定字段
    bool applyHumanTemplate(quint64 newThingAddr, quint64 srcThingAddr, quint32 newCharId);
    void RenderMapTileLayerAt(const QPointF &scenePos);
    void updateObstacleItems(const QList<int> &regions, const QList<MapAreaData> &areaMetas);

    bool isAttached() const;
    bool hasEditingFocus() const;

    Ui::MainWindow *ui;
    AddrSetting *setting;
    MemoryManager *m_memMgr;
    GameDataReader *m_gameData;
    SpriteAtlas *m_spriteAtlas;
    QTimer *m_refreshTimer;
    GameOverlay *m_overlay = nullptr;

    QGraphicsScene *m_entityScene = nullptr;
    QVector<ThingData> m_thingCache;             // 固定大小实体池，下标即池索引
    QHash<int, QPointF> m_regionOffsets;         // 区域ID → 场景原点偏移
    QHash<int, QSizeF> m_regionSizes;            // 区域ID → 场景区域尺寸

    // 固定实体池图元（槽位 = 实体池索引，预创建后仅更新属性，不重建场景）
    QVector<QGraphicsPixmapItem*> m_thingItems;
    QVector<QGraphicsEllipseItem*> m_thingMarkers;
    QVector<QGraphicsRectItem*> m_playerMarkers;
    QGraphicsPixmapItem *m_leaderMarker = nullptr;
    QVector<quint64> m_thingImageAddrCache;
    QVector<quint8> m_thingImageTypeCache;
    QVector<quint8> m_thingImageSubTypeCache;
    QVector<quint16> m_thingImageSpriteCache;    // 精灵图 id 变化时重取图标
    QPixmap m_itemPixmap;                        // 物体缺图/全透明时的兜底图标
    QPixmap m_zombiePixmap;
    QPixmap m_projectilePixmap;
    QVector<QPixmap> m_playerEntityPixmaps;
    QPixmap m_leaderPixmap;
    QGraphicsItemGroup *m_backgroundGroup = nullptr; // 区域背景/标签组
    QString m_layoutSignature;                   // 区域布局签名，变化时重建背景
    QGraphicsItemGroup *m_obstacleGroup = nullptr;   // 地图障碍物图块组（统一开关控制）
    QString m_obstacleSignature;                     // 障碍物元数据签名（区域/指针/尺寸），变化时重建
    QString m_obstacleContentSignature;              // 障碍物单元格内容哈希，捕获同指针下的内容变化

    // 拖拽实体状态
    bool m_draggingEntity = false;
    quint64 m_dragAddr = 0;
    QGraphicsItem *m_dragItem = nullptr;
    QPointF m_dragOffset;
    QHash<quint64, int> m_dragStartRegions;

    QList<CharacterData> m_charCache;
    MissionStateData m_missionCache;
    QStringList m_weaponNames;
    QVector<WeaponInfo> m_weaponInfos;   // 与 m_weaponNames 同步，供武器属性面板使用
    QSpinBox *m_slotCountSpin = nullptr; // 武器槽数量 1~3

    enum EntityMode { SelectMode, ResizeMode, MoveMode };
    EntityMode m_entityMode = SelectMode;

    quint64 m_selectedThingAddr = 0;             // 唯一的中心实体地址
    int m_entityAreaFilter = -1;

    QList<QString> resourceNames;
    QList<QString> statNames;

    // 脚本控制台：DeathForth 词索引与命令历史（仅本次会话）
    DfWordIndex m_dfWords;
    QString m_dfWordDir;
    QStringList m_cmdHistory;
    int m_cmdHistoryPos = 0;
    QString m_cmdHistoryDraft;

    bool m_updatingUI = false;
};

#endif // MAINWINDOW_H