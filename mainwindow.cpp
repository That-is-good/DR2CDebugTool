#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "Interaction/gameoverlay.h"
#include "Script/scripttemplatepicker.h"
#include <algorithm>
#include <random>
#include <cmath>
#include <QSet>
#include <QDialog>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QLabel>
#include <QVBoxLayout>
#include <QEventLoop>
#include <QFileDialog>
#include <QTextStream>
#include <QDateTime>
#include <QMenu>
#include <QAction>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QGraphicsRectItem>
#include <QGraphicsPixmapItem>
#include <QGraphicsSimpleTextItem>
#include <QGraphicsEllipseItem>
#include <QScrollBar>
#include <QPainter>
#include <QPair>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QTimer>
#include <QCoreApplication>
#include <cstring>
#include <QRandomGenerator>
#include <limits>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , setting(new AddrSetting(this))
    , m_memMgr(new MemoryManager(this))
    , m_gameData(new GameDataReader(m_memMgr, this))
    , m_spriteAtlas(new SpriteAtlas(m_memMgr))
    , m_refreshTimer(new QTimer(this))
{
    // 顺序与实践一致：1=LOOT_FOOD 2=LOOT_GAS 3=LOOT_MEDICAL
    // 4=LOOT_BULLET 5=LOOT_RIFLE_SHELL 6=LOOT_SHOTGUN_SHELL 7=LOOT_JUNK
    resourceNames = {
        tr("无"), tr("食物"), tr("汽油"), tr("医疗"), tr("子弹"), tr("步枪弹"), tr("霰弹"), tr("废料")
    };
    statNames = {
        tr("士气"), tr("态度"), tr("镇静"), tr("魅力"), tr("智慧"), tr("忠诚"), tr("医疗"),
        tr("机械"), tr("射击"), tr("力量"), tr("灵巧"), tr("体能"), tr("活力")
    };
    ui->setupUi(this);
    setupUI();
    setupConnections();
    setWindowTitle(tr("加拿大的死亡之路调试工具"));
    QString configPath = QCoreApplication::applicationDirPath() + "/config.json";
    setting->loadFromFile(configPath);
    setBase();
}

MainWindow::~MainWindow()
{
    QString configPath = QCoreApplication::applicationDirPath() + "/config.json";
    setting->saveToFile(configPath);
    if (m_overlay)
        m_overlay->setActive(false);
    m_memMgr->detachProcess();
    disconnect(m_memMgr, &MemoryManager::processDetached, 0, 0);
    setControlsEnabled(false);
    m_refreshTimer->stop();
    delete m_spriteAtlas;
    m_spriteAtlas = nullptr;
    delete ui;
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    // 控制台输入框：↑↓ 历史、Tab 补全（带修饰键时保留默认行为，避免 Shift+Tab 等误触发）
    if (watched == ui->cmdplainTextEdit && event->type() == QEvent::KeyPress) {
        QKeyEvent *ke = static_cast<QKeyEvent *>(event);
        if (ke->modifiers() == Qt::NoModifier) {
            if (ke->key() == Qt::Key_Up) {
                consoleHistoryStep(-1);
                return true;
            }
            if (ke->key() == Qt::Key_Down) {
                consoleHistoryStep(1);
                return true;
            }
            if (ke->key() == Qt::Key_Tab) {
                consoleComplete();
                return true;
            }
        }
    }

    if (m_entityMode == ResizeMode
        && watched == ui->entitygraphicsView->viewport()
        && event->type() == QEvent::Wheel) {
        QWheelEvent *we = static_cast<QWheelEvent*>(event);
        const qreal factor = we->angleDelta().y() > 0 ? 1.15 : 1.0 / 1.15;
        ui->entitygraphicsView->scale(factor, factor);
        return true;
    }

    if (m_entityMode == SelectMode
        && watched == ui->entitygraphicsView->viewport()) {
        if (event->type() == QEvent::MouseButtonPress) {
            QMouseEvent *me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton) {
                QGraphicsItem *item = nullptr;
                for (QGraphicsItem *candidate : ui->entitygraphicsView->items(me->pos())) {
                    if (candidate->data(0).toULongLong() != 0) {
                        item = candidate;
                        break;
                    }
                }
                quint64 addr = item ? item->data(0).toULongLong() : 0;
                if (addr != 0) {
                    if (!item->isSelected()) {
                        m_entityScene->clearSelection();
                        item->setSelected(true);
                    }
                    m_draggingEntity = true;
                    m_dragAddr = addr;
                    m_dragItem = item;
                    m_dragOffset = item->mapFromScene(ui->entitygraphicsView->mapToScene(me->pos()));
                    m_dragStartRegions.clear();
                    for (auto *selected : m_entityScene->selectedItems()) {
                        const quint64 selectedAddr = selected->data(0).toULongLong();
                        if (selectedAddr != 0)
                            m_dragStartRegions.insert(
                                selectedAddr, regionContainingScenePos(selected->scenePos()));
                    }
                    m_refreshTimer->stop();
                    return true;
                }
            }
        } else if (event->type() == QEvent::MouseMove && m_draggingEntity) {
            QMouseEvent *me = static_cast<QMouseEvent*>(event);
            if (m_dragItem) {
                const QPointF scenePos = ui->entitygraphicsView->mapToScene(me->pos());
                const QPointF requestedPos = scenePos - m_dragOffset;
                const QPointF delta = requestedPos - m_dragItem->pos();
                for (auto *sel : m_entityScene->selectedItems()) {
                    if (sel->data(0).toULongLong() != 0)
                        sel->setPos(sel->pos() + delta);
                }
                updateEntityMarkerPositions();
            }
            return true;
        } else if (event->type() == QEvent::MouseButtonRelease && m_draggingEntity) {
            m_draggingEntity = false;
            if (isAttached()) {
                const auto selectedItems = m_entityScene->selectedItems();
                for (auto *sel : selectedItems) {
                    const quint64 addr = sel->data(0).toULongLong();
                    if (addr == 0) continue;
                    int region = regionContainingScenePos(sel->scenePos());
                    if (region < 0)
                        region = m_dragStartRegions.value(addr, 0);
                    const QPointF reboundPos = clampEntityPos(sel, sel->scenePos(), region);
                    moveEntityToScenePos(addr, reboundPos);
                }
            }
            m_dragAddr = 0;
            m_dragItem = nullptr;
            m_dragOffset = QPointF();
            m_dragStartRegions.clear();
            if (isAttached())
                m_refreshTimer->start();
            return true;
        }
    }

    return QMainWindow::eventFilter(watched, event);
}

// ==================== 辅助 ====================
bool MainWindow::isAttached() const
{
    return m_memMgr && m_memMgr->isAttached();
}

int MainWindow::selectedCharacterIndex() const
{
    if (ui->charaSelcomboBox->currentIndex() < 0)
        return -1;
    return ui->charaSelcomboBox->currentData().toInt();
}

ThingData *MainWindow::thingByAddr(quint64 addr)
{
    for (auto &th : m_thingCache)
        if (th.addr == addr)
            return &th;
    return nullptr;
}

quint64 MainWindow::selectedEntityAddr() const
{
    const auto items = m_entityScene->selectedItems();
    if (items.isEmpty()) return 0;
    return items.first()->data(0).toULongLong();
}

QList<quint64> MainWindow::selectedEntityAddrs() const
{
    QList<quint64> addrs;
    for (const auto *item : m_entityScene->selectedItems()) {
        quint64 addr = item->data(0).toULongLong();
        if (addr != 0)
            addrs.append(addr);
    }
    return addrs;
}

void MainWindow::applyEntityFlagsToAddrs(const QList<quint64> &addrs, bool set, quint8 flag)
{
    for (quint64 addr : addrs) {
        m_gameData->modifyThing(addr, [&](ThingData &th) {
            switch (flag) {
            case 0: th.nocollide   = set ? 1 : 0; break;
            case 1: th.vision[0]   = set ? 1 : 0; break; // 隐身(unseen)
            case 2: th.vision[1]   = set ? 1 : 0; break; // 不绘制(invisible)
            case 3: th.no_hit      = set ? 1 : 0; break; // 不可被击中
            case 4: th.nopick      = set ? 1 : 0; break; // 不可拾取
            case 5: th.glow        = set ? 1 : 0; break; // 发光
            default: break;
            }
        });
    }
    //refreshEntityView();
}

bool MainWindow::hasEditingFocus() const
{
    QWidget *w = QApplication::focusWidget();
    if (!w) return false;
    if (qobject_cast<QLineEdit*>(w)) return true;
    if (qobject_cast<QSpinBox*>(w)) return true;
    if (qobject_cast<QDoubleSpinBox*>(w)) return true;
    // 注意：QComboBox 是选择控件，不视为编辑焦点，避免角色下拉框阻止刷新
    return false;
}

// ==================== UI 初始化 ====================
void MainWindow::setupUI()
{
    ui->filterProcessText->setPlaceholderText(tr("输入进程名过滤..."));
    setupEntityView();
    setupCharacterStatTable();
    setupCharacterResourceTable();
    setupCharacterWeaponTable();
    setupMissionResourceTable();
    setupMissionWeaponTable();

    ui->entityAreacomboBox->addItem(tr("全部"), -1);
    ui->selectEntityMode->setChecked(true);
    onEntityModeChanged();
    setControlsEnabled(false);
    m_refreshTimer->setInterval(500);

    QMenu *fileMenu = ui->menubar->addMenu(tr("文件"));
    QAction *exportAction = fileMenu->addAction(tr("导出数据..."));
    connect(exportAction, &QAction::triggered, this, &MainWindow::onExportData);

    // 世界交互：覆盖在游戏窗口上的透明层（悬停高亮 + 拖拽），开关在设置里
    m_overlay = new GameOverlay(m_memMgr, this);
}

void MainWindow::setControlsEnabled(bool enabled)
{
    ui->tabWidget->setEnabled(enabled);
    if (!enabled) {
        ui->processcomboBox->setEnabled(true);
        ui->refreshProcessBtn->setEnabled(true);
        ui->attachProceesBtn->setEnabled(true);
        ui->filterProcessText->setEnabled(true);
    }
}

void MainWindow::setupConnections()
{
    connect(ui->settingBtn, &QPushButton::clicked, this, &MainWindow::onSetting);
    connect(ui->refreshProcessBtn, &QPushButton::clicked, this, &MainWindow::onRefreshProcess);
    connect(ui->attachProceesBtn, &QPushButton::clicked, this, &MainWindow::onAttachProcess);
    connect(ui->filterProcessText, &QLineEdit::returnPressed, this, [this]() {
        onFilterProcessChanged(ui->filterProcessText->text());
    });

    connect(ui->charaSelcomboBox, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onCharacterSelected);

    for (auto *edit : {ui->charaNameplainTextEdit, ui->charaPerkplainTextEdit,
                        ui->charaTraitplainTextEdit, ui->charaDescplainTextEdit})
        connect(edit, &QLineEdit::returnPressed, this, [this]() {
            if (!m_updatingUI) onCharacterEditChanged();
        });

    connect(ui->charaHpspinBox, QOverload<int>::of(&QSpinBox::valueChanged),
            this, [this](int) { if (!m_updatingUI) onCharacterSpinBoxChanged(); });
    connect(ui->charaSpeeddoubleSpinBox, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
            this, [this](double) { if (!m_updatingUI) onCharacterSpinBoxChanged(); });
    connect(ui->charaStatus1spinBox, QOverload<int>::of(&QSpinBox::valueChanged),
            this, [this](int) { if (!m_updatingUI) onCharacterSpinBoxChanged(); });
    connect(ui->charaStatus2spinBox, QOverload<int>::of(&QSpinBox::valueChanged),
            this, [this](int) { if (!m_updatingUI) onCharacterSpinBoxChanged(); });

    for (auto *cb : {ui->charaFemalecheckBox, ui->charaPetcheckBox})
        connect(cb, &QCheckBox::toggled, this, [this]() {
            if (!m_updatingUI) onCharacterCheckBoxToggled();
        });

    connect(ui->charaMainEventsBtn, &QPushButton::clicked,
            this, &MainWindow::onCharacterSetMainEvents);

    connect(static_cast<QStandardItemModel*>(ui->charaStattableView->model()),
            &QStandardItemModel::dataChanged, this, &MainWindow::onCharacterStatChanged);
    connect(static_cast<QStandardItemModel*>(ui->charaResourcetableView->model()),
            &QStandardItemModel::dataChanged, this, &MainWindow::onCharacterResourceChanged);
    connect(static_cast<QStandardItemModel*>(ui->charaWeapontableView->model()),
            &QStandardItemModel::dataChanged, this, &MainWindow::onCharacterWeaponChanged);

    connect(ui->entityAreacomboBox, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onEntityAreaFilterChanged);
    connect(ui->showObstaclesCheckBox, &QCheckBox::toggled, this, [this](bool) {
        refreshEntityView();
    });
    connect(ui->entitygraphicsView, &QGraphicsView::customContextMenuRequested,
            this, &MainWindow::onEntityMenu);

    connect(ui->selectEntityMode, &QRadioButton::toggled, this, &MainWindow::onEntityModeChanged);
    connect(ui->resizeScreenMode, &QRadioButton::toggled, this, &MainWindow::onEntityModeChanged);
    connect(ui->moveScreenMode, &QRadioButton::toggled, this, &MainWindow::onEntityModeChanged);

    // 全局资源表格编辑提交后才写回游戏；只监听 clicked 会在编辑前触发，编辑后的值没有写入，
    // 下一次定时刷新又会用旧值覆盖表格，表现为“修改后会被还原”。
    connect(static_cast<QStandardItemModel*>(ui->missionResourcetableView->model()),
            &QStandardItemModel::dataChanged, this,
            [this](const QModelIndex &topLeft, const QModelIndex &, const QList<int> &) {
                if (!m_updatingUI && topLeft.column() == 1)
                    onMissionChanged();
            });

    connect(ui->cmdplainTextEdit, &QLineEdit::returnPressed, this, &MainWindow::onCmdSend);
    ui->cmdplainTextEdit->installEventFilter(this);
    ui->cmdLogplainTextEdit->setMaximumBlockCount(1000);
    ui->cmdLogplainTextEdit->appendPlainText(
        tr("DeathForth 脚本控制台：输入 /help 查看用法与词库检索。"));

    connect(m_refreshTimer, &QTimer::timeout, this, &MainWindow::onRefreshTimer);

    connect(m_memMgr, &MemoryManager::processAttached, this, [this]() {
        quint64 base = m_memMgr->moduleBaseAddress();
        m_gameData->setModuleBase(base);
        m_gameData->setLayout(m_memMgr->gameLayout());
        statusBar()->showMessage(QString(tr("已附加: %1 (PID: %2) 模块基址: 0x%3"))
            .arg(m_memMgr->attachedProcessName())
            .arg(m_memMgr->attachedProcessId())
            .arg(base, 0, 16));
        if (!m_memMgr->gameLayout().warning.isEmpty()) {
            statusBar()->showMessage(m_memMgr->gameLayout().warning, 10000);
        }
        m_spriteAtlas->setGameDirectory(m_memMgr->gameDirectory());
        m_spriteAtlas->setBuildSheetReport(setting->GetSaveSheetReport());
        if (!m_spriteAtlas->refresh()) {
            statusBar()->showMessage(m_spriteAtlas->lastError(), 8000);
        } else if (m_memMgr->gameLayout().warning.isEmpty()) {
            statusBar()->showMessage(
                tr("精灵图集就绪：运行时扫描到 %1 张").arg(m_spriteAtlas->scannedSheets()), 6000);
        }
        // 图集内容变了，物体图标缓存作废，强制重新取精灵图
        m_thingImageAddrCache.fill(0);
        m_thingImageSpriteCache.fill(0xFFFF);
        m_obstacleSignature.clear();
        m_obstacleContentSignature.clear();
        // 图集还原报告：排查 mod 图集匹配时可在设置里打开，默认不写文件
        if (setting->GetSaveSheetReport()) {
            const QString sheetReport = m_spriteAtlas->sheetReport();
            if (!sheetReport.isEmpty()) {
                QFile sheetFile(QCoreApplication::applicationDirPath()
                                + QStringLiteral("/sprite_sheets.txt"));
                if (sheetFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
                    sheetFile.write(sheetReport.toUtf8());
            }
        }
        refreshAll();
        m_refreshTimer->start();
        setControlsEnabled(true);
        const bool scriptAvailable =
            m_memMgr->hasFunction(GameResolver::Function::ScriptEvaluateStringSafe);
        // 帮助与词库检索不依赖脚本函数，输入框保持可用；发送时再检查
        ui->cmdplainTextEdit->setEnabled(true);
        if (!scriptAvailable) {
            ui->cmdplainTextEdit->setToolTip(tr("此游戏构建未能识别脚本执行函数，只能使用 /help、/words 等内置命令。"));
        } else {
            ui->cmdplainTextEdit->setToolTip(QString());
        }
        // 脚本词库延迟到首次 help/Tab 时扫描，避免拖慢附加
        m_dfWordDir = m_memMgr->gameDirectory();
        consoleAppend(tr("已附加；输入 /help 查看控制台用法。"));
        // 附加后应用设置里的行为开关
        m_memMgr->SetFocusKeep(setting->GetKeepGameActive());
        if (m_overlay)
            m_overlay->setActive(setting->GetWorldInteraction());
    });
    connect(m_memMgr, &MemoryManager::processDetached, this, [this]() {
        m_gameData->setModuleBase(0);
        m_gameData->setLayout(GameResolver::Layout{});
        statusBar()->showMessage(tr("已分离"));
        setControlsEnabled(false);
        m_refreshTimer->stop();
        m_dfWordDir.clear();
        consoleAppend(tr("已分离游戏，控制台命令不可用。"));
        if (m_overlay)
            m_overlay->setActive(false);
        if (m_obstacleGroup)
            m_obstacleGroup->setVisible(false);
        m_obstacleSignature.clear();
        m_obstacleContentSignature.clear();
    });
    connect(m_memMgr, &MemoryManager::attachError, this, [this](const QString &err) {
        statusBar()->showMessage(tr("错误: ") + err);
        QMessageBox::warning(this, tr("错误"), err);
    });
}

// ==================== 视图初始化 ====================
void MainWindow::setupEntityView()
{
    const QString iconsPath = QCoreApplication::applicationDirPath() + "/Icons";
    // 玩家图标仍从 Icons/player 里随机取；僵尸/投掷物/物体兜底各有专用图标
    m_itemPixmap.load(iconsPath + "/Item.png");
    m_zombiePixmap.load(iconsPath + "/Zombie.png");
    m_projectilePixmap.load(iconsPath + "/Projectile.png");
    m_leaderPixmap.load(iconsPath + "/leader.png");

    // 实体面板的障碍物/地图图块按 16px 格子显示：物品、投掷物图标缩到 16px 基准，
    // 僵尸图标按 24px 角色基准缩放；玩家图标本身就是 24x24，与游戏角色尺寸一致。
    auto scaleIconToBox = [](const QPixmap &pixmap, int box) {
        if (pixmap.isNull() || (pixmap.width() <= box && pixmap.height() <= box))
            return pixmap;
        return pixmap.scaled(box, box, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    };
    m_itemPixmap = scaleIconToBox(m_itemPixmap, 16);
    m_projectilePixmap = scaleIconToBox(m_projectilePixmap, 16);
    m_zombiePixmap = scaleIconToBox(m_zombiePixmap, 24);

    const QStringList imageFilters = {"*.png", "*.jpg", "*.jpeg", "*.bmp"};
    auto loadPixmapDirectory = [&imageFilters](const QString &path) {
        QVector<QPixmap> pixmaps;
        const QFileInfoList files = QDir(path).entryInfoList(
            imageFilters, QDir::Files, QDir::Name);
        for (const QFileInfo &file : files) {
            QPixmap pixmap(file.absoluteFilePath());
            if (!pixmap.isNull())
                pixmaps.append(pixmap);
        }
        return pixmaps;
    };
    m_playerEntityPixmaps = loadPixmapDirectory(iconsPath + "/player");

    m_entityScene = new QGraphicsScene(this);
    ui->entitygraphicsView->setScene(m_entityScene);
    ui->entitygraphicsView->setContextMenuPolicy(Qt::CustomContextMenu);
    ui->entitygraphicsView->setRenderHint(QPainter::Antialiasing, true);
    ui->entitygraphicsView->setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    ui->entitygraphicsView->setRubberBandSelectionMode(Qt::IntersectsItemShape);
    ui->entitygraphicsView->setMouseTracking(true);
    ui->entitygraphicsView->viewport()->installEventFilter(this);
}

void MainWindow::onEntityModeChanged()
{
    if (ui->selectEntityMode->isChecked()) {
        m_entityMode = SelectMode;
        ui->entitygraphicsView->setDragMode(QGraphicsView::RubberBandDrag);
    } else if (ui->resizeScreenMode->isChecked()) {
        m_entityMode = ResizeMode;
        ui->entitygraphicsView->setDragMode(QGraphicsView::NoDrag);
    } else if (ui->moveScreenMode->isChecked()) {
        m_entityMode = MoveMode;
        ui->entitygraphicsView->setDragMode(QGraphicsView::ScrollHandDrag);
    } else {
        m_entityMode = SelectMode;
        ui->entitygraphicsView->setDragMode(QGraphicsView::RubberBandDrag);
    }

    // 切换模式时更新实体图元的可选状态
    for (auto *item : m_entityScene->items()) {
        if (item->data(0).toULongLong() != 0) {
            item->setFlag(QGraphicsItem::ItemIsSelectable, m_entityMode == SelectMode);
        }
    }
}

void MainWindow::setupCharacterStatTable()
{
    QStandardItemModel *m = new QStandardItemModel(13, 6, this);
    m->setHorizontalHeaderLabels({tr("属性"), tr("基础值"), tr("临时值"), tr("附加值"), tr("有效值"), tr("是否已知")});
    for (int i = 0; i < 13; ++i) {
        QStandardItem *nameItem = new QStandardItem(statNames[i]);
        nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
        m->setItem(i, 0, nameItem);
        m->setItem(i, 1, new QStandardItem("0"));
        m->setItem(i, 2, new QStandardItem("0"));
        m->setItem(i, 3, new QStandardItem("0"));
        QStandardItem *effItem = new QStandardItem("0");
        effItem->setFlags(effItem->flags() & ~Qt::ItemIsEditable);
        m->setItem(i, 4, effItem);
        QStandardItem *dispItem = new QStandardItem();
        dispItem->setFlags(dispItem->flags() | Qt::ItemIsUserCheckable);
        dispItem->setCheckable(true);
        m->setItem(i, 5, dispItem);
    }
    QTableView *t = ui->charaStattableView;
    t->setModel(m);
    t->horizontalHeader()->setStretchLastSection(true);
    t->setItemDelegateForColumn(1, new SpinBoxDelegate(-128, 127, this));
    t->setItemDelegateForColumn(2, new SpinBoxDelegate(-128, 127, this));
    t->setItemDelegateForColumn(3, new SpinBoxDelegate(-128, 127, this));
}

void MainWindow::setupCharacterResourceTable()
{
    QStandardItemModel *m = new QStandardItemModel(resourceNames.length(), 2, this);
    m->setHorizontalHeaderLabels({tr("资源"), tr("数量")});
    for (int i = 0; i < resourceNames.length(); ++i) {
        QStandardItem *nameItem = new QStandardItem(resourceNames[i]);
        nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
        m->setItem(i, 0, nameItem);
        m->setItem(i, 1, new QStandardItem("0"));
    }
    ui->charaResourcetableView->setModel(m);
    ui->charaResourcetableView->horizontalHeader()->setStretchLastSection(true);
    ui->charaResourcetableView->setItemDelegateForColumn(1, new SpinBoxDelegate(-999999, 999999, this));
}

void MainWindow::setupCharacterWeaponTable()
{
    QStandardItemModel *m = new QStandardItemModel(3, 3, this);
    m->setHorizontalHeaderLabels({tr("武器"), tr("数量"), tr("锁定")});
    ui->charaWeapontableView->setModel(m);

    // 武器槽数量：对应原生 .carrying.slot_count!（CHARACTER + 0x2AC）
    m_slotCountSpin = new QSpinBox(this);
    m_slotCountSpin->setRange(0, 3);
    m_slotCountSpin->setValue(3);
    auto *slotRow = new QHBoxLayout;
    slotRow->addWidget(new QLabel(tr("武器槽数量"), this));
    slotRow->addWidget(m_slotCountSpin);
    slotRow->addStretch();
    if (auto *layer = qobject_cast<QVBoxLayout*>(ui->charaWeaponResourceLayer->layout()))
        layer->insertLayout(1, slotRow);
    connect(m_slotCountSpin, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &MainWindow::onSlotCountChanged);

    for (int i = 0; i < 3; ++i) {
        QPushButton *btn = new QPushButton(tr("(空)"), this);
        int slotIndex = i;
        connect(btn, &QPushButton::clicked, this, [this, slotIndex]() {
            onWeaponButtonClicked(-1, slotIndex);
        });
        ui->charaWeapontableView->setIndexWidget(m->index(i, 0), btn);
        m->setItem(i, 1, new QStandardItem("0"));
        QStandardItem *lockItem = new QStandardItem();
        lockItem->setFlags(lockItem->flags() | Qt::ItemIsUserCheckable);
        lockItem->setCheckable(true);
        m->setItem(i, 2, lockItem);
    }
    ui->charaWeapontableView->horizontalHeader()->setStretchLastSection(true);
    ui->charaWeapontableView->setItemDelegateForColumn(1, new SpinBoxDelegate(-999, 999, this));
}

void MainWindow::setupMissionResourceTable()
{
    QTableView *t = ui->missionResourcetableView;
    QStandardItemModel *m = new QStandardItemModel(resourceNames.length(), 2, this);
    m->setHorizontalHeaderLabels({tr("资源"), tr("数量")});
    for (int i = 0; i < resourceNames.length(); ++i) {
        QStandardItem *nameItem = new QStandardItem(resourceNames[i]);
        nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
        m->setItem(i, 0, nameItem);
        m->setItem(i, 1, new QStandardItem("0"));
    }
    t->setModel(m);
    t->horizontalHeader()->setStretchLastSection(true);
    t->setItemDelegateForColumn(1, new SpinBoxDelegate(-999999, 999999, this));
}

void MainWindow::setupMissionWeaponTable()
{
    QGridLayout *grid = qobject_cast<QGridLayout*>(ui->missionWeapon->layout());
    if (!grid) {
        grid = new QGridLayout(ui->missionWeapon);
        ui->missionWeapon->setLayout(grid);
    }
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 5; ++col) {
            int idx = row * 5 + col;
            QWidget *cell = new QWidget(this);
            QHBoxLayout *hbox = new QHBoxLayout(cell);
            hbox->setContentsMargins(1, 1, 1, 1);

            QPushButton *btn = new QPushButton(tr("(空)"), this);
            connect(btn, &QPushButton::clicked, this, [this, idx]() {
                onStorageWeaponClicked(idx);
            });
            hbox->addWidget(btn);

            QSpinBox *sb = new QSpinBox(this);
            sb->setRange(0, 999);
            connect(sb, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
                if (!m_updatingUI) onMissionChanged();
            });
            hbox->addWidget(sb);

            grid->addWidget(cell, row, col);
        }
    }
}

// ==================== 设置 / 进程 ====================
void MainWindow::setBase()
{
    m_gameData->SetLength(setting->GetLength());
    m_refreshTimer->setInterval(setting->GetUpdateFrequency());
}

void MainWindow::onSetting()
{
    if (setting->isHidden()) {
        setting->exec();
        setBase();
        // 行为开关立即生效（附加状态下）
        if (isAttached()) {
            m_memMgr->SetFocusKeep(setting->GetKeepGameActive());
            if (m_overlay)
                m_overlay->setActive(setting->GetWorldInteraction());
        }
    }
}

void MainWindow::onRefreshProcess() { refreshProcessList(); }

void MainWindow::onFilterProcessChanged(const QString &text)
{
    Q_UNUSED(text);
    refreshProcessList();
}

void MainWindow::onAttachProcess()
{
    int idx = ui->processcomboBox->currentIndex();
    if (idx < 0) {
        QMessageBox::information(this, tr("提示"), tr("请选择进程"));
        return;
    }
    quint32 pid = ui->processcomboBox->currentData().toUInt();
    m_memMgr->attachProcessById(pid);
}

void MainWindow::refreshProcessList()
{
    QString filter = ui->filterProcessText->text();
    QString cur = ui->processcomboBox->currentText();
    ui->processcomboBox->clear();
    for (const auto &p : m_memMgr->enumerateProcesses()) {
        QString name = p["name"].toString();
        quint32 pid = p["pid"].toUInt();
        if (!filter.isEmpty() && !name.contains(filter, Qt::CaseInsensitive)
            && !QString::number(pid).contains(filter))
            continue;
        ui->processcomboBox->addItem(QString("%1 (PID: %2)").arg(name).arg(pid), pid);
    }
    int idx = ui->processcomboBox->findText(cur);
    if (idx >= 0) ui->processcomboBox->setCurrentIndex(idx);
}

// ==================== 角色 ====================
void MainWindow::onCharacterSelected(int)
{
    int idx = selectedCharacterIndex();
    if (idx >= 0 && isAttached())
        refreshCharacterData(idx);
}

void MainWindow::onCharacterEditChanged()
{
    int i = selectedCharacterIndex();
    if (i < 0 || i >= m_charCache.size() || m_updatingUI) return;
    QString name  = ui->charaNameplainTextEdit->text();
    QString perk  = ui->charaPerkplainTextEdit->text();
    QString trait = ui->charaTraitplainTextEdit->text();
    QString desc  = ui->charaDescplainTextEdit->text();
    m_charCache[i] = m_gameData->modifyCharacter(i, [&](CharacterData &ch) {
        ch.name = name;
        ch.perk = perk;
        ch.trait = trait;
        ch.description = desc;
    });
}

void MainWindow::onCharacterSpinBoxChanged()
{
    int i = selectedCharacterIndex();
    if (i < 0 || i >= m_charCache.size() || m_updatingUI) return;
    int hp = ui->charaHpspinBox->value();
    float spd = static_cast<float>(ui->charaSpeeddoubleSpinBox->value());
    int mf0 = ui->charaStatus1spinBox->value();
    int mf1 = ui->charaStatus2spinBox->value();
    m_charCache[i] = m_gameData->modifyCharacter(i, [&](CharacterData &ch) {
        ch.health = hp;
        ch.speed_bonus = spd;
        ch.mod_flags[0] = mf0;
        ch.mod_flags[1] = mf1;
    });
}

void MainWindow::onCharacterCheckBoxToggled()
{
    int i = selectedCharacterIndex();
    if (i < 0 || i >= m_charCache.size() || m_updatingUI) return;
    quint16 female = ui->charaFemalecheckBox->isChecked() ? 1 : 0;
    quint16 pet = ui->charaPetcheckBox->isChecked() ? 1 : 0;
    m_charCache[i] = m_gameData->modifyCharacter(i, [&](CharacterData &ch) {
        ch.femalePet[0] = female;
        ch.femalePet[1] = pet;
    });
}

void MainWindow::onCharacterStatChanged(const QModelIndex &topLeft, const QModelIndex &)
{
    if (m_updatingUI) return;
    int i = selectedCharacterIndex();
    if (i < 0 || i >= m_charCache.size()) return;

    int col = topLeft.column();
    int row = topLeft.row();
    QStandardItemModel *sm = static_cast<QStandardItemModel*>(ui->charaStattableView->model());

    if (col >= 1 && col <= 3) {
        bool ok;
        qint8 uiBase[13], uiTemp[13], uiBonus[13];
        for (int k = 0; k < 13; ++k) {
            uiBase[k]  = static_cast<qint8>(sm->item(k, 1)->text().toInt(&ok)); if (!ok) return;
            uiTemp[k]  = static_cast<qint8>(sm->item(k, 2)->text().toInt(&ok)); if (!ok) return;
            uiBonus[k] = static_cast<qint8>(sm->item(k, 3)->text().toInt(&ok)); if (!ok) return;
        }
        m_charCache[i] = m_gameData->modifyCharacter(i, [&](CharacterData &ch) {
            for (int k = 0; k < 13; ++k) {
                ch.stats[1][k] = uiBase[k];
                ch.stats[2][k] = uiTemp[k];
                ch.stats[3][k] = uiBonus[k];
            }
        });
        m_updatingUI = true;
        for (int k = 0; k < 13; ++k) {
            int effective = uiBase[k] + uiTemp[k] + uiBonus[k];
            sm->item(k, 4)->setText(QString::number(effective));
        }
        m_updatingUI = false;
    } else if (col == 5) {
        bool known = sm->item(row, 5)->checkState() == Qt::Checked;
        m_charCache[i] = m_gameData->modifyCharacter(i, [&](CharacterData &ch) {
            ch.stats[0][row] = known ? 1 : 0;
        });
    }
}

void MainWindow::onCharacterResourceChanged(const QModelIndex &topLeft, const QModelIndex &)
{
    if (m_updatingUI) return;
    int i = selectedCharacterIndex();
    if (i < 0 || i >= m_charCache.size() || topLeft.column() != 1) return;

    QStandardItemModel *rm = static_cast<QStandardItemModel*>(ui->charaResourcetableView->model());
    int newRes[8];
    int cnt = resourceNames.length();
    for (int r = 0; r < cnt; ++r) {
        bool ok;
        newRes[r] = rm->item(r, 1)->text().toInt(&ok);
        if (!ok) newRes[r] = m_charCache[i].resource[r];
    }
    m_charCache[i] = m_gameData->modifyCharacter(i, [&](CharacterData &ch) {
        for (int r = 0; r < cnt; ++r)
            ch.resource[r] = newRes[r];
    });
}

void MainWindow::onCharacterWeaponChanged(const QModelIndex &topLeft, const QModelIndex &)
{
    if (m_updatingUI) return;
    int i = selectedCharacterIndex();
    if (i < 0 || i >= m_charCache.size()) return;
    int col = topLeft.column();
    int slot = topLeft.row();
    if (col == 1 || col == 2) {
        QStandardItemModel *wm = static_cast<QStandardItemModel*>(ui->charaWeapontableView->model());
        bool ok;
        int stack = wm->item(slot, 1)->text().toInt(&ok);
        int lock = (wm->item(slot, 2)->checkState() == Qt::Checked) ? 1 : 0;
        m_charCache[i] = m_gameData->modifyCharacter(i, [&](CharacterData &ch) {
            ch.weaponslots[slot][0] = stack;
            ch.weaponslots[slot][2] = lock;
        });
    }
}

void MainWindow::onSlotCountChanged(int count)
{
    if (m_updatingUI || !isAttached()) return;
    int i = selectedCharacterIndex();
    if (i < 0 || i >= m_charCache.size()) return;
    m_charCache[i] = m_gameData->modifyCharacter(i, [&](CharacterData &ch) {
        ch.slotCount = static_cast<quint8>(qBound(0, count, 3));
    });
}

// 修改当前人类角色的 main_events：从 .df 脚本模板挑选词，直接查游戏词典得 xt 并写入角色字段
void MainWindow::onCharacterSetMainEvents()
{
    if (!isAttached()) return;
    const int i = selectedCharacterIndex();
    if (i < 0 || i >= m_charCache.size()) return;

    consoleEnsureWords(); // 脚本模板来源：延迟加载 .df 词索引

    QApplication::setOverrideCursor(Qt::WaitCursor);
    const ScriptTemplateProbeResult probe = probeScriptTemplates(&m_dfWords, 3, m_memMgr);
    QApplication::restoreOverrideCursor();

    ScriptTemplateDialog picker(&m_dfWords, 3, scriptTemplateSlotName(3),
                                probe.available, probe.probed, this);
    if (picker.exec() != QDialog::Accepted)
        return;
    const QString word = picker.selectedWord().trimmed();
    if (word.isEmpty())
        return;

    // 重新读取一次，避免对话框期间角色被替换或缓存过期
    const CharacterData before = m_gameData->readCharacter(i);
    if (before.addr == 0) {
        QMessageBox::warning(this, tr("无法设置脚本"),
                             tr("当前角色结构地址无效，请刷新角色列表后重试。"));
        return;
    }

    // 直接查询游戏 DeathForth 词典得到脚本字 xt（未加载词经确认后加载来源 .df），
    // 再写入已逆向的 CharacterData.main_events (+0x2DC)；不使用 #character，也不要求角色绑定实体存在。
    const quint32 xt = resolveScriptWordXtWithLoad(&m_dfWords, 3, word, m_memMgr, this);
    if (xt == 0)
        return;
    const quint32 oldPtr = before.main_events;
    if (xt == oldPtr) {
        QMessageBox::warning(this, tr("脚本未生效"),
                             tr("已选择脚本模板 %1，但 main_events 指针与原值相同，无需修改。")
                                 .arg(word));
        return;
    }

    m_gameData->modifyCharacter(i, [xt](CharacterData &ch) { ch.main_events = xt; });
    const quint32 newPtr = m_gameData->readCharacter(i).main_events;
    if (newPtr != xt) {
        QMessageBox::warning(this, tr("设置脚本失败"),
                             tr("main_events 写入后校验失败，请检查角色是否仍然有效。"));
        return;
    }

    m_charCache[i].main_events = newPtr;
    refreshCharacterData(i);
}

void MainWindow::refreshCharacterData(int ci)
{
    if (!isAttached() || ci < 0 || ci >= m_charCache.size()) return;

    const auto &ch = m_charCache[ci];
    m_updatingUI = true;

    ui->charaThingplainTextEdit->setText(QString::number(ch.id[1]));
    ui->charaNameplainTextEdit->setText(ch.name);
    ui->charaPerkplainTextEdit->setText(ch.perk);
    ui->charaTraitplainTextEdit->setText(ch.trait);
    ui->charaDescplainTextEdit->setText(ch.description);
    ui->charaHpspinBox->setValue(ch.health);
    ui->charaSpeeddoubleSpinBox->setValue(ch.speed_bonus);
    ui->charaFemalecheckBox->setChecked(ch.femalePet[0] != 0);
    ui->charaPetcheckBox->setChecked(ch.femalePet[1] != 0);
    ui->charaStatus1spinBox->setValue(ch.mod_flags[0]);
    ui->charaStatus2spinBox->setValue(ch.mod_flags[1]);
    ui->charaMainEventslineEdit->setText(
        ch.main_events ? QStringLiteral("0x%1").arg(ch.main_events, 8, 16, QChar('0'))
                       : tr("无"));

    QStandardItemModel *statM = static_cast<QStandardItemModel*>(ui->charaStattableView->model());
    for (int i = 0; i < 13; ++i) {
        statM->item(i, 1)->setText(QString::number(ch.stats[1][i]));
        statM->item(i, 2)->setText(QString::number(ch.stats[2][i]));
        statM->item(i, 3)->setText(QString::number(ch.stats[3][i]));
        int effective = ch.stats[1][i] + ch.stats[2][i] + ch.stats[3][i];
        statM->item(i, 4)->setText(QString::number(effective));
        statM->item(i, 5)->setCheckState(ch.stats[0][i] ? Qt::Checked : Qt::Unchecked);
    }

    QStandardItemModel *resM = static_cast<QStandardItemModel*>(ui->charaResourcetableView->model());
    for (int i = 0; i < resourceNames.length(); ++i)
        resM->item(i, 1)->setText(QString::number(ch.resource[i]));

    QStandardItemModel *wpM = static_cast<QStandardItemModel*>(ui->charaWeapontableView->model());
    for (int i = 0; i < 3; ++i) {
        int wid = ch.weaponslots[i][1];
        QPushButton *btn = qobject_cast<QPushButton*>(ui->charaWeapontableView->indexWidget(wpM->index(i, 0)));
        btn->setText((wid > 0 && wid < m_weaponNames.size()) ? m_weaponNames[wid] : tr("(空)"));
        wpM->item(i, 1)->setText(QString::number(ch.weaponslots[i][0]));
        wpM->item(i, 2)->setCheckState(ch.weaponslots[i][2] ? Qt::Checked : Qt::Unchecked);
    }
    if (m_slotCountSpin)
        m_slotCountSpin->setValue(qBound(0, static_cast<int>(ch.slotCount), 3));

    m_updatingUI = false;
}

// ==================== 武器按钮 ====================
void MainWindow::onWeaponButtonClicked(int charIndex, int slot)
{
    if (!isAttached()) return;
    if (charIndex == -1) charIndex = selectedCharacterIndex();
    if (charIndex < 0 || charIndex >= m_charCache.size()) return;

    WeaponDialog dlg(m_weaponNames, m_weaponInfos, m_spriteAtlas, this);
    if (dlg.exec() == QDialog::Accepted) {
        int wid = dlg.selectedWeaponIndex();
        if (wid < 0) return;
        m_charCache[charIndex] = m_gameData->modifyCharacter(charIndex, [&](CharacterData &ch) {
            ch.weaponslots[slot][1] = wid;
        });
        QStandardItemModel *m = static_cast<QStandardItemModel*>(ui->charaWeapontableView->model());
        QPushButton *btn = static_cast<QPushButton*>(ui->charaWeapontableView->indexWidget(m->index(slot, 0)));
        btn->setText(m_weaponNames.value(wid, tr("(空)")));
    }
}

void MainWindow::onStorageWeaponClicked(int slotIndex)
{
    if (!isAttached()) return;
    WeaponDialog dlg(m_weaponNames, m_weaponInfos, m_spriteAtlas, this);
    if (dlg.exec() == QDialog::Accepted) {
        int wid = dlg.selectedWeaponIndex();
        if (wid < 0) return;
        m_missionCache.storage_slots[slotIndex][0] = wid;
        QGridLayout *grid = qobject_cast<QGridLayout*>(ui->missionWeapon->layout());
        if (grid) {
            int r = slotIndex / 5, c = slotIndex % 5;
            QLayoutItem *li = grid->itemAtPosition(r, c);
            if (li) {
                QWidget *cell = li->widget();
                if (cell) {
                    QSpinBox *sb = cell->findChild<QSpinBox*>();
                    if (sb) m_missionCache.storage_slots[slotIndex][1] = sb->value();
                    QPushButton *btn = cell->findChild<QPushButton*>();
                    if (btn) btn->setText(m_weaponNames.value(wid, tr("(空)")));
                }
            }
        }
        m_gameData->writeMission(m_missionCache);
    }
}

// ==================== 实体 ====================
void MainWindow::onEntityAreaFilterChanged(int idx)
{ m_entityAreaFilter = ui->entityAreacomboBox->itemData(idx).toInt(); refreshEntityView(); }

int MainWindow::regionContainingScenePos(const QPointF &scenePos) const
{
    for (auto it = m_regionOffsets.constBegin(); it != m_regionOffsets.constEnd(); ++it) {
        const int mapid = it.key();
        const QPointF origin = it.value();
        const QSizeF sz = m_regionSizes.value(mapid, QSizeF());
        if (scenePos.x() >= origin.x() && scenePos.x() <= origin.x() + sz.width()
            && scenePos.y() >= origin.y() && scenePos.y() <= origin.y() + sz.height())
            return mapid;
    }
    return -1;
}

int MainWindow::regionFromScenePos(const QPointF &scenePos) const
{
    const int region = regionContainingScenePos(scenePos);
    return region >= 0 ? region : (m_entityAreaFilter >= 0 ? m_entityAreaFilter : 0);
}

QPointF MainWindow::clampEntityPos(const QGraphicsItem *item, const QPointF &scenePos,
                                   int region) const
{
    const QRectF bounds = item->boundingRect();
    const QPointF origin = m_regionOffsets.value(region, QPointF(0, 0));
    const QSizeF size = m_regionSizes.value(region, QSizeF());
    if (size.isEmpty()) return scenePos;

    return QPointF(
        qBound(origin.x() - bounds.left(), scenePos.x(),
               origin.x() + size.width() - bounds.right()),
        qBound(origin.y() - bounds.top(), scenePos.y(),
               origin.y() + size.height() - bounds.bottom()));
}

void MainWindow::updateEntityMarkerPositions()
{
    const int count = std::min(m_thingItems.size(), m_thingMarkers.size());
    for (int slot = 0; slot < count; ++slot) {
        QGraphicsPixmapItem *item = m_thingItems[slot];
        if (!item || !item->isVisible()) continue;

        const QPointF pos = item->scenePos();
        m_thingMarkers[slot]->setPos(pos);
        m_playerMarkers[slot]->setPos(pos);
        if (m_leaderMarker && m_leaderMarker->isVisible()
            && item->data(1).toUInt() == m_leaderMarker->data(1).toUInt())
            m_leaderMarker->setPos(pos);
    }
}

void MainWindow::rebuildEntityBackground(const QList<int> &regions,
                                         const QHash<int, QSizeF> &sizes,
                                         const QSet<int> &inactiveRegions)
{
    if (m_backgroundGroup) {
        m_entityScene->removeItem(m_backgroundGroup);
        delete m_backgroundGroup;
    }

    m_backgroundGroup = new QGraphicsItemGroup();
    m_backgroundGroup->setZValue(-10);
    m_entityScene->addItem(m_backgroundGroup);

    for (int mapid : regions) {
        const QPointF origin = m_regionOffsets.value(mapid);
        const QSizeF size = sizes.value(mapid);
        QGraphicsRectItem *rect = m_entityScene->addRect(
            origin.x(), origin.y(), size.width(), size.height(),
            QPen(QColor(210, 190, 210), 2),
            inactiveRegions.contains(mapid)
                ? QBrush(Qt::NoBrush)
                : QBrush(QColor("#5C5059")));
        m_backgroundGroup->addToGroup(rect);

        QGraphicsSimpleTextItem *label = m_entityScene->addSimpleText(
            QString(tr("区域%1")).arg(mapid));
        label->setBrush(QColor(200, 200, 200));
        label->setPos(origin.x() + 4, origin.y() + 4);
        m_backgroundGroup->addToGroup(label);
    }
}

void MainWindow::updateObstacleItems(const QList<int> &regions,
                                     const QList<MapAreaData> &areaMetas)
{
    if (!ui->showObstaclesCheckBox->isChecked()) {
        if (m_obstacleGroup) {
            m_entityScene->removeItem(m_obstacleGroup);
            delete m_obstacleGroup;
            m_obstacleGroup = nullptr;
        }
        m_obstacleSignature.clear();
        m_obstacleContentSignature.clear();
        return;
    }

    QString sig = QStringLiteral("on|") + m_layoutSignature;
    for (int mapid : regions) {
        const MapAreaData meta = (mapid >= 0 && mapid < areaMetas.size())
            ? areaMetas.at(mapid) : MapAreaData();
        sig += QStringLiteral("%1:%2:%3x%4;")
                   .arg(mapid)
                   .arg(meta.cell_data)
                   .arg(meta.width)
                   .arg(meta.height);
    }

    // 元数据未变时再比对单元格内容：同尺寸房间切换可能复用 cell_data 地址，
    // 门/可交互图块也会原地改写同一块数据，只看指针与宽高会漏刷。
    auto contentSignature = [&]() {
        QString content;
        for (int mapid : regions) {
            const MapAreaData meta = (mapid >= 0 && mapid < areaMetas.size())
                ? areaMetas.at(mapid) : MapAreaData();
            content += QString::number(m_gameData->readMapObstacleContentHash(meta), 16);
            content += QLatin1Char(';');
        }
        return content;
    };

    const bool metaUnchanged = (sig == m_obstacleSignature && m_obstacleGroup != nullptr);
    if (metaUnchanged) {
        const QString content = contentSignature();
        if (content == m_obstacleContentSignature)
            return;
        m_obstacleContentSignature = content;
    } else {
        m_obstacleSignature = sig;
        m_obstacleContentSignature.clear();
    }

    if (m_obstacleGroup) {
        m_entityScene->removeItem(m_obstacleGroup);
        delete m_obstacleGroup;
        m_obstacleGroup = nullptr;
    }

    auto *group = new QGraphicsItemGroup();
    group->setZValue(-5);
    m_entityScene->addItem(group);

    // 无精灵图的碰撞图块用半透明橙色方块标记
    QPixmap fallbackMarker(12, 12);
    fallbackMarker.fill(Qt::transparent);
    {
        QPainter p(&fallbackMarker);
        p.setPen(QPen(QColor(255, 150, 0), 1));
        p.setBrush(QColor(255, 150, 0, 70));
        p.drawRect(1, 1, 9, 9);
    }

    for (int mapid : regions) {
        const MapAreaData meta = (mapid >= 0 && mapid < areaMetas.size())
            ? areaMetas.at(mapid) : MapAreaData();
        if (!meta.valid() || meta.cell_data == 0)
            continue;
        const QVector<MapObstacleData> obstacles = m_gameData->readMapObstacles(meta);
        if (obstacles.isEmpty())
            continue;

        const QPointF origin = m_regionOffsets.value(mapid, QPointF(0, 0));
        const qreal scaleX = (meta.scale_x > 0) ? meta.scale_x : 1.0;
        const qreal scaleY = (meta.scale_y > 0) ? meta.scale_y : 1.0;
        const qreal cellW = (meta.tile_width > 0 ? meta.tile_width : 16) * scaleX;
        const qreal cellH = (meta.tile_height > 0 ? meta.tile_height : 16) * scaleY;

        for (const MapObstacleData &ob : obstacles) {
            bool drewAny = false;
            const bool hadAnyLayer = (ob.layerCount > 0);
            // 游戏按精灵帧原始像素尺寸居中绘制：16px 图块占 1 格，special32 等大精灵按原尺寸；
            // 只有地图区域自身缩放时同步缩放。
            const qreal spriteScaleX = cellW / 16.0;
            const qreal spriteScaleY = cellH / 16.0;

            auto addLayerItem = [&](quint32 spriteId, const MapObstacleLayerData &layer,
                                    const QString &tipPrefix) {
                QString sheetFile;
                QImage image = m_spriteAtlas->cellImage(spriteId, &sheetFile);
                if (image.isNull())
                    return false;
                const int targetW = qMax(1, qRound(image.width() * spriteScaleX));
                const int targetH = qMax(1, qRound(image.height() * spriteScaleY));
                if (targetW != image.width() || targetH != image.height())
                    image = image.scaled(targetW, targetH, Qt::IgnoreAspectRatio,
                                         Qt::FastTransformation);
                const QPixmap pixmap = QPixmap::fromImage(image);
                auto *item = new QGraphicsPixmapItem(pixmap);
                item->setOffset(-pixmap.width() / 2.0, -pixmap.height() / 2.0);
                QTransform tf;
                if (layer.flipX)
                    tf.scale(-1, 1);
                if (layer.rot)
                    tf.rotate(90.0 * layer.rot);
                item->setTransform(tf);
                item->setPos(origin.x() + (ob.tileX + 0.5) * cellW + layer.offX * scaleX,
                             origin.y() + (ob.tileY + 0.5) * cellH - layer.offY * scaleY);
                item->setZValue(-5);
                item->setAcceptedMouseButtons(Qt::NoButton);
                item->setFlag(QGraphicsItem::ItemIsSelectable, false);
                item->setToolTip(QString(MainWindow::tr("%1：图块%2 | 区域：%3\n格子：%4, %5\n精灵：%6 (%7)"))
                                     .arg(tipPrefix)
                                     .arg(ob.tileId)
                                     .arg(mapid)
                                     .arg(ob.tileX)
                                     .arg(ob.tileY)
                                     .arg(spriteId)
                                     .arg(sheetFile));
                group->addToGroup(item);
                return true;
            };

            for (int li = 0; li < ob.layerCount; ++li) {
                const MapObstacleLayerData &layer = ob.layers[li];
                if (addLayerItem(layer.spriteId, layer, tr("障碍物")))
                    drewAny = true;
                // 游戏 id13 货架回调：layer3 且 tile+0x10D 非 0 时额外叠加 frame+16
                if (ob.tileId == 13 && layer.layer == 3 && ob.shelfOverlay != 0) {
                    if (addLayerItem(static_cast<quint32>(layer.spriteId) + 16,
                                     layer, tr("货架上层")))
                        drewAny = true;
                }
            }

            if (drewAny || !hadAnyLayer)
                continue;

            // 有图层但图集里找不到对应帧时，用半透明橙色方块占位
            auto *marker = new QGraphicsPixmapItem(fallbackMarker);
            marker->setOffset(-fallbackMarker.width() / 2.0,
                              -fallbackMarker.height() / 2.0);
            marker->setPos(origin.x() + (ob.tileX + 0.5) * cellW,
                           origin.y() + (ob.tileY + 0.5) * cellH);
            marker->setZValue(-5);
            marker->setAcceptedMouseButtons(Qt::NoButton);
            marker->setFlag(QGraphicsItem::ItemIsSelectable, false);
            marker->setToolTip(QString(tr("障碍物：图块%1 | 区域：%2\n格子：%3, %4"))
                                   .arg(ob.tileId)
                                   .arg(mapid)
                                   .arg(ob.tileX)
                                   .arg(ob.tileY));
            group->addToGroup(marker);
        }
    }
    m_obstacleGroup = group;
    if (!metaUnchanged)
        m_obstacleContentSignature = contentSignature();
}

void MainWindow::ensureEntityItems(int poolSize)
{
    if (m_thingItems.size() == poolSize)
        return;

    for (auto *item : m_thingItems)
        if (item) { m_entityScene->removeItem(item); delete item; }
    for (auto *marker : m_thingMarkers)
        if (marker) { m_entityScene->removeItem(marker); delete marker; }
    for (auto *marker : m_playerMarkers)
        if (marker) { m_entityScene->removeItem(marker); delete marker; }
    if (m_leaderMarker) {
        m_entityScene->removeItem(m_leaderMarker);
        delete m_leaderMarker;
        m_leaderMarker = nullptr;
    }

    m_thingItems.fill(nullptr, poolSize);
    m_thingMarkers.fill(nullptr, poolSize);
    m_playerMarkers.fill(nullptr, poolSize);
    m_thingImageAddrCache.fill(0, poolSize);
    m_thingImageTypeCache.fill(0, poolSize);
    m_thingImageSubTypeCache.fill(0, poolSize);
    m_thingImageSpriteCache.fill(0xFFFF, poolSize);

    for (int slot = 0; slot < poolSize; ++slot) {
        QGraphicsPixmapItem *item = new QGraphicsPixmapItem();
        item->setAcceptHoverEvents(true);
        item->setData(0, 0);
        item->setData(1, 0);
        item->setVisible(false);
        item->setFlag(QGraphicsItem::ItemIsSelectable, m_entityMode == SelectMode);
        m_entityScene->addItem(item);
        m_thingItems[slot] = item;

        QGraphicsEllipseItem *centerMarker = new QGraphicsEllipseItem(-16, -16, 32, 32);
        centerMarker->setPen(QPen(QColor(255, 200, 0), 3));
        centerMarker->setBrush(QBrush(QColor(255, 200, 0, 60)));
        centerMarker->setAcceptedMouseButtons(Qt::NoButton);
        centerMarker->setFlag(QGraphicsItem::ItemIsSelectable, false);
        centerMarker->setVisible(false);
        centerMarker->setZValue(-8);
        m_entityScene->addItem(centerMarker);
        m_thingMarkers[slot] = centerMarker;

        QGraphicsRectItem *playerMarker = new QGraphicsRectItem();
        playerMarker->setPen(QPen(Qt::red, 2));
        playerMarker->setBrush(Qt::NoBrush);
        playerMarker->setData(0, 0);
        playerMarker->setAcceptedMouseButtons(Qt::NoButton);
        playerMarker->setZValue(5);
        playerMarker->setVisible(false);
        m_entityScene->addItem(playerMarker);
        m_playerMarkers[slot] = playerMarker;
    }
}

void MainWindow::moveEntityToScenePos(quint64 addr, const QPointF &scenePos)
{
    if (!addr || !isAttached()) return;
    const int region = regionFromScenePos(scenePos);
    const QPointF origin = m_regionOffsets.value(region, QPointF(0, 0));
    const float x = static_cast<float>(scenePos.x() - origin.x());
    const float y = static_cast<float>(scenePos.y() - origin.y());
    
    //float delta2d[2] = {0, 0};
    m_gameData->modifyThing(addr, [&](ThingData &th) {
        th.mapid = static_cast<quint8>(region);
        th.vec3d[0][0] = x;
        th.vec3d[0][1] = y;
    });
    statusBar()->showMessage(QString(tr("已移动实体至区域%1 (X:%2 Y:%3)"))
                                 .arg(region)
                                 .arg(x, 0, 'f', 1)
                                 .arg(y, 0, 'f', 1));
    //refreshEntityView();
}

void MainWindow::openSpawnDialog(const QPointF &scenePos)
{
    if (!isAttached()) return;

    consoleEnsureWords(); // 脚本模板来源：延迟加载 .df 词索引
    SpawnDialog dlg(m_memMgr, m_gameData, m_spriteAtlas, &m_dfWords,
                    SpawnDialog::Mode::Create, nullptr, this);
    const bool timerWasActive = m_refreshTimer->isActive();
    m_refreshTimer->stop();
    const int result = dlg.exec();
    if (timerWasActive)
        m_refreshTimer->start();

    if (result == QDialog::Accepted)
        spawnFromRequest(dlg.request(), scenePos);
}

void MainWindow::spawnFromRequest(const SpawnRequest &request, const QPointF &scenePos)
{
    if (!isAttached()) return;

    quint64 ptr = 0;
    quint32 newCharSlot = 0;
    if (request.weaponId >= 0) {
        if (!m_memMgr->hasFunction(GameResolver::Function::CreateWeaponEntity)) {
            statusBar()->showMessage(tr("此游戏构建未能识别武器生成函数，已取消"));
            return;
        }
        ptr = m_memMgr->CreateWeaponEntity(request.weaponId);
        if (!ptr) {
            statusBar()->showMessage(tr("生成武器失败（武器索引无效或实体池已满）"));
            return;
        }
    } else if (request.kind == 1 && request.templateThingAddr != 0) {
        // 带模板的人类：自己分配角色槽，绑定后再把模板角色数据写进去
        if (!m_memMgr->hasFunction(GameResolver::Function::FreeThing)) {
            statusBar()->showMessage(tr("此游戏构建未能识别实体释放函数，已禁用人类生成以避免留下未清理实体"));
            return;
        }
        ptr = m_memMgr->AllocateEntity(1);
        if (!ptr) {
            statusBar()->showMessage(tr("生成实体失败"));
            return;
        }
        newCharSlot = m_memMgr->AllocateCharacterSlot();
        if (!newCharSlot) {
            m_memMgr->FreeThing(ptr);
            statusBar()->showMessage(tr("生成实体失败: 角色池已满"));
            return;
        }
        if (!m_memMgr->Assigncharactertothing(ptr, newCharSlot)) {
            m_memMgr->FreeThing(ptr);
            statusBar()->showMessage(tr("生成实体失败: 无法绑定角色数据"));
            return;
        }
    } else {
        ptr = onSpawnEntity(static_cast<uint>(request.kind));
        if (!ptr || ptr == static_cast<quint64>(-1))
            return;
    }

    // 模板人类的外观：用户没有手动指定精灵时沿用模板
    ThingData templateThing;
    if (request.kind == 1 && request.templateThingAddr != 0 && request.spriteId == 0)
        templateThing = m_gameData->readThing(request.templateThingAddr);

    const int region = regionFromScenePos(scenePos);
    const QPointF origin = m_regionOffsets.value(region, QPointF(0, 0));
    const float x = static_cast<float>(scenePos.x() - origin.x());
    const float y = static_cast<float>(scenePos.y() - origin.y());

    m_gameData->modifyThing(ptr, [&](ThingData &th) {
        th.mapid = static_cast<quint8>(region);
        th.vec3d[0][0] = x;
        th.vec3d[0][1] = y;
        // 武器实体的精灵图由 CreateWeaponEntity 按武器索引写入，此处不覆盖
        if (request.weaponId < 0 && request.spriteId != 0) {
            th.spriteid = static_cast<quint16>(request.spriteId);
        } else if (request.kind == 1 && request.templateThingAddr != 0
                   && templateThing.id != 0 && templateThing.spriteid != 0) {
            th.spriteid = templateThing.spriteid;
        }
        if (request.aiState != 0)
            th.ai_state = request.aiState;
        if (request.amountDirty)
            th.amount = request.amount;
        if (request.lootDirty)
            th.loot = static_cast<quint8>(request.loot);
        if (request.vehicleDirty) {
            th.chassis = request.chassis;
            th.chassis_max = request.chassisMax;
            th.engine = request.engine;
            th.engine_max = request.engineMax;
            th.armour = request.armour;
            th.armour_max = request.armourMax;
            th.speed = request.speed;
            th.speed_max = request.speedMax;
            th.repair = request.repair;
            th.mpg = request.mpg;
            // 游戏自身生成载具时质量为 1000，普通实体只有 1，不补会导致车一碰就飞
            th.phy[0] = 1000.0f;
        }
        if (request.hitpoints > 0)
            th.hitpoints = request.hitpoints;
        for (int i = 0; i < 3; ++i) {
            if (!request.scriptDirty[i])
                continue;
            if (i == 0) th.cyoa = request.scripts[i];
            else if (i == 1) th.events = request.scripts[i];
            else th.action = request.scripts[i];
        }
    });

    bool templateApplied = false;
    if (newCharSlot && request.templateThingAddr) {
        // 立即覆盖一次；游戏有时会在生成后的下一帧初始化角色，延迟再覆盖一次
        templateApplied = applyHumanTemplate(ptr, request.templateThingAddr, newCharSlot);
        const quint64 thingAddr = ptr;
        const quint64 templateAddr = request.templateThingAddr;
        const quint32 charId = newCharSlot;
        const quint32 createdId = m_gameData->readThing(ptr).id;
        QTimer::singleShot(500, this, [this, thingAddr, templateAddr, charId, createdId]() {
            // 延迟复制前确认还是同一个实体，避免实体被回收后误写到复用的槽
            if (isAttached() && createdId != 0
                && m_gameData->readThing(thingAddr).id == createdId) {
                applyHumanTemplate(thingAddr, templateAddr, charId);
            }
        });
    }

    statusBar()->showMessage(templateApplied ? tr("已生成实体（已应用模板角色）")
                                             : tr("已生成实体"));
}

// 从模板人类复制角色数据到新实体的角色槽。
// 直接按 CHARACTER_SIZE 做原始结构复制（外观、状态、资源、武器等全部字段），
// 然后修正角色与实体的绑定字段：
//   +0x00 角色 ID   -> 本次分配到的角色 ID
//   +0x04 实体 ID   -> 新实体的 ID（AssignCharacterToThing 也是写这里）
// 角色与实体的对应关系用 char.id[1] == thing.id 定位，不依赖角色槽编号语义。
bool MainWindow::applyHumanTemplate(quint64 newThingAddr, quint64 srcThingAddr, quint32 newCharId)
{
    const ThingData srcThing = m_gameData->readThing(srcThingAddr);
    const ThingData newThing = m_gameData->readThing(newThingAddr);
    if (srcThing.id == 0 || newThing.id == 0)
        return false;

    const QList<CharacterData> chars = m_gameData->readAllCharacters();
    const CharacterData *src = nullptr;
    const CharacterData *dst = nullptr;
    for (const CharacterData &ch : chars) {
        // 实体 ID 只有 16 位（Assign 写入的是 word），高位可能是残留值
        const quint16 boundId = static_cast<quint16>(ch.id[1] & 0xFFFF);
        if (!src && boundId == srcThing.id)
            src = &ch;
        if (!dst && boundId == newThing.id)
            dst = &ch;
    }
    if (!src || !dst) {
        statusBar()->showMessage(tr("已生成，但未找到模板或新角色数据，模板未复制"), 5000);
        return false;
    }
    if (src->addr == dst->addr)
        return false;

    const quint32 size = m_gameData->characterSize();
    if (size < 8 || size > (1u << 20)) {
        statusBar()->showMessage(tr("角色结构大小异常，模板未复制"), 5000);
        return false;
    }

    QByteArray buf(static_cast<int>(size), '\0');
    if (!m_memMgr->readMemory(src->addr, buf.data(), size)) {
        statusBar()->showMessage(tr("读取模板角色数据失败"), 5000);
        return false;
    }

    // 修正身份与绑定：
    //   角色 ID 用本次分配到的值（若返回值看起来像指针则保留原值）；
    //   实体 ID 写 char+4 的低 16 位，高 16 位沿用新角色原来的内容。
    quint32 charId = newCharId;
    if (newCharId == 0
        || newCharId > static_cast<quint32>(m_gameData->maxCharacters()) + 1) {
        charId = dst->id[0];
    }
    quint32 dstLink = dst->id[1];
    dstLink = (dstLink & 0xFFFF0000u) | newThing.id;
    std::memcpy(buf.data(), &charId, sizeof(charId));
    std::memcpy(buf.data() + 4, &dstLink, sizeof(dstLink));

    if (!m_memMgr->writeMemory(dst->addr, buf.constData(), size)) {
        statusBar()->showMessage(tr("实体已生成，但写入角色数据失败"), 5000);
        return false;
    }
    return true;
}

void MainWindow::RenderMapTileLayerAt(const QPointF &scenePos){
    if (!isAttached()) return;
    const int region = regionFromScenePos(scenePos);
    // const QPointF origin = m_regionOffsets.value(region, QPointF(0, 0));
    // const float x = static_cast<float>(scenePos.x() - origin.x());
    // const float y = static_cast<float>(scenePos.y() - origin.y());
    if (m_memMgr->SwitchActiveTileLayer(region)) {
        statusBar()->showMessage(tr("已设置渲染图层"));
    } else {
        statusBar()->showMessage(tr("设置图层失败"));
    }
}

void MainWindow::refreshEntityView()
{
    if (!isAttached()) return;
    if (m_draggingEntity) return;

    m_thingCache = m_gameData->readAllThings(); // 固定大小实体池，下标即池索引

    // 按过滤条件筛选可见实体
    QVector<ThingData> visible;
    visible.reserve(m_thingCache.size());
    for (const auto &th : m_thingCache) {
        if (th.id == 0) continue;
        if (m_entityAreaFilter >= 0 && th.mapid != m_entityAreaFilter) continue;
        visible.append(th);
    }

    // 动态刷新区域组合框：只保留"全部" + 实际存在的区域
    {
        QSet<int> areaSet;
        for (const auto &th : m_thingCache)
            if (th.id != 0)
                areaSet.insert(th.mapid);

        if (areaSet.size() != ui->entityAreacomboBox->count() - 1) {
            int prevArea = m_entityAreaFilter;
            ui->entityAreacomboBox->blockSignals(true);
            ui->entityAreacomboBox->clear();
            ui->entityAreacomboBox->addItem(tr("全部"), -1);
            QList<int> areas = areaSet.values();
            std::sort(areas.begin(), areas.end());
            for (int a : areas)
                ui->entityAreacomboBox->addItem(QString(tr("区域%1")).arg(a), a);
            int restoreIdx = 0;
            for (int i = 0; i < ui->entityAreacomboBox->count(); ++i)
                if (ui->entityAreacomboBox->itemData(i).toInt() == prevArea) { restoreIdx = i; break; }
            ui->entityAreacomboBox->setCurrentIndex(restoreIdx);
            m_entityAreaFilter = ui->entityAreacomboBox->itemData(restoreIdx).toInt();
            ui->entityAreacomboBox->blockSignals(false);
        }
    }

    // 读取区域元数据，计算场景偏移
    QSet<int> visibleRegions;
    for (const auto &th : visible)
        visibleRegions.insert(th.mapid);

    int maxMapId = 0;
    for (int mapid : visibleRegions)
        maxMapId = std::max(maxMapId, static_cast<int>(mapid));

    QList<MapAreaData> areaMetas = m_gameData->readAllMapAreas(maxMapId);

    const qreal margin = 40.0;
    const int columns = 3;
    qreal cursorX = margin;
    qreal cursorY = margin;
    qreal rowHeight = 0.0;

    QList<int> sortedRegions = visibleRegions.values();
    std::sort(sortedRegions.begin(), sortedRegions.end());

    QHash<int, QSizeF> regionSizes;
    QSet<int> inactiveRegions;
    for (int mapid : sortedRegions) {
        MapAreaData meta = (mapid < areaMetas.size()) ? areaMetas[mapid] : MapAreaData();
        qreal w = meta.pixel_width > 0 ? meta.pixel_width : (meta.width * meta.tile_width);
        qreal h = meta.pixel_height > 0 ? meta.pixel_height : (meta.height * meta.tile_height);
        if (w <= 0) w = 1024.0;
        if (h <= 0) h = 1024.0;
        const qreal scaleX = (meta.scale_x > 0) ? meta.scale_x : 1.0;
        const qreal scaleY = (meta.scale_y > 0) ? meta.scale_y : 1.0;
        w *= scaleX;
        h *= scaleY;
        regionSizes.insert(mapid, QSizeF(w, h));
        if (!meta.valid())
            inactiveRegions.insert(mapid); // 无元数据的区域暂不绘制背景，仅保留实体
    }

    // 网格布局各区域（含无元数据区域，保证偏移连贯）
    QHash<int, QPointF> newOffsets;
    int col = 0;
    for (int i = 0; i < sortedRegions.size(); ++i) {
        const int mapid = sortedRegions[i];
        const QSizeF sz = regionSizes[mapid];
        newOffsets.insert(mapid, QPointF(cursorX, cursorY));
        rowHeight = std::max(rowHeight, sz.height());
        ++col;
        if (col >= columns && i + 1 < sortedRegions.size()) {
            cursorX = margin;
            cursorY += rowHeight + margin;
            rowHeight = 0.0;
            col = 0;
        } else {
            cursorX += sz.width() + margin;
        }
    }

    // 布局签名：区域集合 + 尺寸，决定是否需要重建背景
    QString layoutSig;
    for (int mapid : sortedRegions) {
        const QSizeF sz = regionSizes[mapid];
        layoutSig += QString("%1:%2x%3;").arg(mapid).arg((int)sz.width()).arg((int)sz.height());
    }

    const bool layoutChanged = (layoutSig != m_layoutSignature);

    if (layoutChanged) {
        m_regionOffsets = newOffsets;
        m_regionSizes = regionSizes;
        m_layoutSignature = layoutSig;

        rebuildEntityBackground(sortedRegions, m_regionSizes, inactiveRegions);
    }

    const int poolSize = m_gameData->maxThings();
    ensureEntityItems(poolSize);
    updateObstacleItems(sortedRegions, areaMetas);

    if (!m_leaderMarker) {
        m_leaderMarker = new QGraphicsPixmapItem(m_leaderPixmap);
        m_leaderMarker->setOffset(-m_leaderPixmap.width() / 2.0,
                                  -m_leaderPixmap.height() - 4.0);
        m_leaderMarker->setAcceptedMouseButtons(Qt::NoButton);
        m_leaderMarker->setZValue(5);
        m_leaderMarker->setData(0, 0);
        m_leaderMarker->setData(1, 0);
        m_leaderMarker->setVisible(false);
        m_entityScene->addItem(m_leaderMarker);
    }
    m_leaderMarker->setVisible(false);
    m_leaderMarker->setData(1, 0);

    // ---- 每个槽位：仅更新属性，不重建图元 ----
    const quint32 leaderCharSlot = m_gameData->readMissionStateLeaderChar();
    quint32 leaderEntityId = 0;
    if (leaderCharSlot > 0
        && leaderCharSlot <= static_cast<quint32>(m_gameData->maxCharacters())) {
        const CharacterData leader = m_gameData->readCharacter(
            static_cast<qint32>(leaderCharSlot - 1));
        leaderEntityId = leader.id[1];
    }
    const auto playerCharSlots = m_gameData->readMissionStatePlayerChar();
    QSet<quint32> playerEntityIds;
    for (quint32 charSlot : playerCharSlots) {
        if (charSlot == 0 || charSlot > static_cast<quint32>(m_gameData->maxCharacters()))
            continue;
        const CharacterData player = m_gameData->readCharacter(
            static_cast<qint32>(charSlot - 1));
        if (player.id[1] != 0)
            playerEntityIds.insert(player.id[1]);
    }

    int aliveCount = 0;
    for (int slot = 0; slot < poolSize; ++slot) {
        const ThingData &th = m_thingCache[slot];
        QGraphicsPixmapItem *item = m_thingItems[slot];
        QGraphicsEllipseItem *marker = m_thingMarkers[slot];
        QGraphicsRectItem *playerMarker = m_playerMarkers[slot];

        if (th.id == 0
            || (m_entityAreaFilter >= 0 && th.mapid != m_entityAreaFilter)) {
            item->setVisible(false);
            marker->setVisible(false);
            playerMarker->setVisible(false);
            continue;
        }

        ++aliveCount;

        if (m_thingImageAddrCache[slot] != th.addr
            || m_thingImageTypeCache[slot] != th.type[0]
            || m_thingImageSubTypeCache[slot] != th.type[1]
            || m_thingImageSpriteCache[slot] != th.spriteid) {
            QPixmap pixmap;
            const quint8 iconType = th.type[0];
            if (iconType == 1) {
                // 玩家/人类：从 Icons/player 随机选择一个角色图标
                if (!m_playerEntityPixmaps.isEmpty()) {
                    const int index =
                        QRandomGenerator::global()->bounded(m_playerEntityPixmaps.size());
                    pixmap = m_playerEntityPixmaps.at(index);
                }
            } else if (iconType == 2) {
                pixmap = m_zombiePixmap;
            } else if (iconType == 4) {
                pixmap = m_projectilePixmap;
            } else if (iconType == 3) {
                // 物体（家具/车辆/武器/掉落物/特殊拾取）：直接使用精灵图，不再用类别图标。
                // 按游戏原始像素尺寸显示，与 16px 地图图块和障碍物保持同一比例。
                QImage image = m_spriteAtlas->spriteImage(th.spriteid);
                if (!image.isNull())
                    pixmap = QPixmap::fromImage(image);
            }

            // 没取到图标，或物体精灵图缺失/整帧透明时，统一用 Item.png
            if (pixmap.isNull())
                pixmap = m_itemPixmap;
            if (!pixmap.isNull()) {
                item->setPixmap(pixmap);
                item->setOffset(-pixmap.width() / 2.0, -pixmap.height() / 2.0);
            } else {
                item->setPixmap(QPixmap(24, 24));
                item->setOffset(-12, -12);
            }
            m_thingImageAddrCache[slot] = th.addr;
            m_thingImageTypeCache[slot] = th.type[0];
            m_thingImageSubTypeCache[slot] = th.type[1];
            m_thingImageSpriteCache[slot] = th.spriteid;
        }

        const QPointF origin = m_regionOffsets.value(th.mapid, QPointF(0, 0));
        const QPointF rawPos(origin.x() + th.vec3d[0][0], origin.y() + th.vec3d[0][1]);
        const QPointF pos = clampEntityPos(item, rawPos, th.mapid);

        item->setPos(pos);
        item->setData(0, QVariant::fromValue(th.addr)); // 地址可能变化（池槽位固定）
        item->setData(1, QVariant::fromValue(th.id));
        item->setToolTip(QString(tr("ID: %1 | %2 | 区域：%3\n地址：0x%4\nX: %5 Y: %6 Z: %7"))
                             .arg(th.id)
                             .arg(th.typeString)
                             .arg(th.mapid)
                             .arg(static_cast<qulonglong>(th.addr), 8, 16, QChar('0'))
                             .arg(th.vec3d[0][0], 0, 'f', 1)
                             .arg(th.vec3d[0][1], 0, 'f', 1)
                             .arg(th.vec3d[0][2], 0, 'f', 1));
        item->setVisible(true);

        const bool isCenter = (th.addr == m_selectedThingAddr);
        marker->setVisible(isCenter);
        if (isCenter)
            marker->setPos(pos);

        if (th.id == leaderEntityId && !m_leaderPixmap.isNull()) {
            m_leaderMarker->setPos(pos);
            m_leaderMarker->setData(1, QVariant::fromValue(th.id));
            m_leaderMarker->setVisible(true);
        }

        if (playerEntityIds.contains(th.id) || th.id == leaderEntityId) {
            playerMarker->setRect(item->boundingRect().adjusted(0, 0, 2, 2));
            playerMarker->setPos(pos);
            playerMarker->setPen(QPen(QColor(0, 200, 200), 3));
            playerMarker->setVisible(true);
        } else {
            playerMarker->setVisible(false);
        }
    }

    ui->entityCountLabel->setText(QString(tr("实体: %1")).arg(aliveCount));
}

// ==================== 实体操作 ====================
void MainWindow::onEntityMenu(const QPoint &pos){
    // pos 为 viewport 坐标，转成场景坐标供"新建"使用
    const QPointF scenePos = ui->entitygraphicsView->mapToScene(pos);

    QGraphicsItem *clickedItem = ui->entitygraphicsView->itemAt(pos);
    quint64 clickedAddr = 0;
    if (clickedItem)
        clickedAddr = clickedItem->data(0).toULongLong();

    // 未命中实体但命中背景/标记时，尝试取最上层实体图元
    if (clickedAddr == 0) {
        for (auto *item : ui->entitygraphicsView->items(pos)) {
            const quint64 a = item->data(0).toULongLong();
            if (a != 0) { clickedAddr = a; break; }
        }
    }

    // 收集操作对象：若有选中实体则用选中集，否则退化为本次点击的实体
    QList<quint64> selAddrs = selectedEntityAddrs();
    if (clickedAddr != 0 && !selAddrs.contains(clickedAddr)) {
        // 点击未选中的实体：仅对该实体操作（并选中它，便于后续克隆/销毁等）
        selAddrs.clear();
        selAddrs.append(clickedAddr);
        m_entityScene->clearSelection();
        if (clickedItem)
            clickedItem->setSelected(true);
    }
    if (selAddrs.isEmpty() && clickedAddr != 0)
        selAddrs.append(clickedAddr);

    QMenu entitytableViewMenu(this);
    QList<QAction*> flagActs;
    QList<bool> flagBools = {true, true, true, true, true, true};
    if (!selAddrs.isEmpty()) {
        entitytableViewMenu.addAction(tr("设置为中心"), this, [this, clickedAddr]() {
            m_selectedThingAddr = clickedAddr;
            statusBar()->showMessage(QString(tr("已设置中心实体: 0x%1"))
                .arg(QString::number(m_selectedThingAddr, 16).toUpper()));
            refreshEntityView(); // 立即刷新以显示高亮圈（图元复用，开销极小）
        });

        QMenu *flagMenu = entitytableViewMenu.addMenu(tr("标志"));
        flagActs.append(flagMenu->addAction(tr("无碰撞")));
        flagActs.append(flagMenu->addAction(tr("隐身")));
        flagActs.append(flagMenu->addAction(tr("不绘制")));
        flagActs.append(flagMenu->addAction(tr("不可被击中")));
        flagActs.append(flagMenu->addAction(tr("不可拾取")));
        flagActs.append(flagMenu->addAction(tr("发光")));
        for (QAction *act : flagActs)
            act->setCheckable(true);
        for (quint64 addr : selAddrs) {
            ThingData *cur = thingByAddr(addr);
            if (!cur) continue;
            flagBools[0] &= (cur->nocollide != 0);
            flagBools[1] &= (cur->vision[0] != 0);
            flagBools[2] &= (cur->vision[1] != 0);
            flagBools[3] &= (cur->no_hit != 0);
            flagBools[4] &= (cur->nopick != 0);
            flagBools[5] &= (cur->glow != 0);
        }
        flagActs[0]->setChecked(flagBools[0]);
        flagActs[1]->setChecked(flagBools[1]);
        flagActs[2]->setChecked(flagBools[2]);
        flagActs[3]->setChecked(flagBools[3]);
        flagActs[4]->setChecked(flagBools[4]);
        flagActs[5]->setChecked(flagBools[5]);

        entitytableViewMenu.addSeparator();
        entitytableViewMenu.addAction(tr("修改位置"), this, [this, selAddrs]() { onEditEntityPosition(selAddrs); });
        entitytableViewMenu.addAction(tr("修改速度"), this, [this, selAddrs]() { onEditEntityVelocity(selAddrs); });
        entitytableViewMenu.addAction(tr("修改物理"), this, [this, selAddrs]() { onEditEntityPhysics(selAddrs); });
        entitytableViewMenu.addAction(tr("修改属性…"), this, [this, selAddrs]() { onEditEntityOther(selAddrs); });
        entitytableViewMenu.addSeparator();
        QAction *destroyAction = entitytableViewMenu.addAction(
            tr("销毁"), this, [this, selAddrs]() { onDestoryEntity(selAddrs); });
        destroyAction->setEnabled(
            m_memMgr->hasFunction(GameResolver::Function::FreeThing));
        entitytableViewMenu.addAction(tr("传送至中心"), this, [this, selAddrs]() { onTeleportToTarget(selAddrs); });
        entitytableViewMenu.addAction(tr("随机交换"), this, [this, selAddrs]() { onSwapEntityPositions(selAddrs); });
        entitytableViewMenu.addAction(tr("克隆"), this, [this, selAddrs]() { onCloneEntity(selAddrs); });
        entitytableViewMenu.addAction(tr("设为玩家实体"), this, [this, clickedAddr]() { onSetAsPlayerEntity(clickedAddr); });
        entitytableViewMenu.addSeparator();
    }

    entitytableViewMenu.addAction(tr("新建实体…"), this, [this, scenePos]() { openSpawnDialog(scenePos); });
    entitytableViewMenu.addAction(tr("设置渲染图层"), this, [this, scenePos]() { RenderMapTileLayerAt(scenePos); });

    // 模态菜单期间暂停定时刷新，避免模型重建
    bool timerWasActive = m_refreshTimer->isActive();
    m_refreshTimer->stop();

    QAction *selectedAction = entitytableViewMenu.exec(ui->entitygraphicsView->viewport()->mapToGlobal(pos));

    if (timerWasActive)
        m_refreshTimer->start();

    if (!selectedAction) return;

    if (flagActs.contains(selectedAction)) {
        int flagIdx = flagActs.indexOf(selectedAction);
        applyEntityFlagsToAddrs(selAddrs, selectedAction->isChecked(), static_cast<quint8>(flagIdx));
    }
}

void MainWindow::onEditEntityPosition(const QList<quint64> &addrs)
{
    if (addrs.isEmpty() || !isAttached()) return;
    ThingData cur = m_gameData->readThing(addrs.first());

    QDialog dlg(this);
    dlg.setWindowTitle(tr("修改位置"));
    QFormLayout *form = new QFormLayout(&dlg);

    QSpinBox *areaSb = new QSpinBox(&dlg);
    areaSb->setRange(-128, 127);
    areaSb->setValue(cur.mapid);
    form->addRow(tr("区域"), areaSb);

    auto makeDSpin = [&dlg](double v) {
        QDoubleSpinBox *sb = new QDoubleSpinBox(&dlg);
        sb->setDecimals(3);
        sb->setRange(-65535.0, 65535.0);
        sb->setValue(v);
        return sb;
    };
    QDoubleSpinBox *x = makeDSpin(static_cast<double>(cur.vec3d[0][0]));
    QDoubleSpinBox *y = makeDSpin(static_cast<double>(cur.vec3d[0][1]));
    QDoubleSpinBox *z = makeDSpin(static_cast<double>(cur.vec3d[0][2]));
    form->addRow(tr("坐标X"), x);
    form->addRow(tr("坐标Y"), y);
    form->addRow(tr("坐标Z"), z);

    QDialogButtonBox *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(box);

    bool timerWasActive = m_refreshTimer->isActive();
    m_refreshTimer->stop();
    if (dlg.exec() == QDialog::Accepted) {
        for (quint64 a : addrs) {
            m_gameData->modifyThing(a, [&](ThingData &th) {
                th.mapid = static_cast<quint8>(areaSb->value());
                th.vec3d[0][0] = static_cast<float>(x->value());
                th.vec3d[0][1] = static_cast<float>(y->value());
                th.vec3d[0][2] = static_cast<float>(z->value());
            });
        }
        //refreshEntityView();
    }
    if (timerWasActive) m_refreshTimer->start();
}

void MainWindow::onEditEntityVelocity(const QList<quint64> &addrs)
{
    if (addrs.isEmpty() || !isAttached()) return;
    ThingData cur = m_gameData->readThing(addrs.first());

    QDialog dlg(this);
    dlg.setWindowTitle(tr("修改速度"));
    QFormLayout *form = new QFormLayout(&dlg);

    auto makeDSpin = [&dlg](double v) {
        QDoubleSpinBox *sb = new QDoubleSpinBox(&dlg);
        sb->setDecimals(3);
        sb->setRange(-65535.0, 65535.0);
        sb->setValue(v);
        return sb;
    };
    QDoubleSpinBox *x = makeDSpin(static_cast<double>(cur.vec3d[1][0]));
    QDoubleSpinBox *y = makeDSpin(static_cast<double>(cur.vec3d[1][1]));
    QDoubleSpinBox *z = makeDSpin(static_cast<double>(cur.vec3d[1][2]));
    form->addRow(tr("速度X"), x);
    form->addRow(tr("速度Y"), y);
    form->addRow(tr("速度Z"), z);

    QDialogButtonBox *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(box);

    bool timerWasActive = m_refreshTimer->isActive();
    m_refreshTimer->stop();
    if (dlg.exec() == QDialog::Accepted) {
        for (quint64 a : addrs) {
            m_gameData->modifyThing(a, [&](ThingData &th) {
                th.vec3d[1][0] = static_cast<float>(x->value());
                th.vec3d[1][1] = static_cast<float>(y->value());
                th.vec3d[1][2] = static_cast<float>(z->value());
            });
        }
        //refreshEntityView();
    }
    if (timerWasActive) m_refreshTimer->start();
}

void MainWindow::onEditEntityPhysics(const QList<quint64> &addrs)
{
    if (addrs.isEmpty() || !isAttached()) return;
    ThingData cur = m_gameData->readThing(addrs.first());

    QDialog dlg(this);
    dlg.setWindowTitle(tr("修改物理"));
    QFormLayout *form = new QFormLayout(&dlg);

    auto makeDSpin = [&dlg](double v) {
        QDoubleSpinBox *sb = new QDoubleSpinBox(&dlg);
        sb->setDecimals(3);
        sb->setRange(-65535.0, 65535.0);
        sb->setValue(v);
        return sb;
    };
    QDoubleSpinBox *mass = makeDSpin(static_cast<double>(cur.phy[0]));
    QDoubleSpinBox *fric = makeDSpin(static_cast<double>(cur.phy[1]));
    QDoubleSpinBox *boun = makeDSpin(static_cast<double>(cur.phy[2]));
    form->addRow(tr("质量"), mass);
    form->addRow(tr("摩擦力"), fric);
    form->addRow(tr("弹跳力"), boun);

    QDialogButtonBox *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(box);

    bool timerWasActive = m_refreshTimer->isActive();
    m_refreshTimer->stop();
    if (dlg.exec() == QDialog::Accepted) {
        for (quint64 a : addrs) {
            m_gameData->modifyThing(a, [&](ThingData &th) {
                th.phy[0] = static_cast<float>(mass->value());
                th.phy[1] = static_cast<float>(fric->value());
                th.phy[2] = static_cast<float>(boun->value());
            });
        }
        //refreshEntityView();
    }
    if (timerWasActive) m_refreshTimer->start();
}

void MainWindow::onEditEntityOther(const QList<quint64> &addrs)
{
    if (addrs.isEmpty() || !isAttached()) return;
    const ThingData cur = m_gameData->readThing(addrs.first());

    // 与“新建实体”共用同一个对话框：修改模式锁定类型并预填当前值
    consoleEnsureWords(); // 脚本模板来源：延迟加载 .df 词索引
    SpawnDialog dlg(m_memMgr, m_gameData, m_spriteAtlas, &m_dfWords,
                    SpawnDialog::Mode::Edit, &cur, this);
    const bool timerWasActive = m_refreshTimer->isActive();
    m_refreshTimer->stop();
    const int result = dlg.exec();
    if (timerWasActive) m_refreshTimer->start();
    if (result != QDialog::Accepted)
        return;

    const SpawnRequest req = dlg.request();
    for (quint64 a : addrs) {
        m_gameData->modifyThing(a, [&](ThingData &th) {
            th.spriteid = static_cast<quint16>(req.spriteId);
            th.hitpoints = req.hitpoints;
            th.ai_state = req.aiState;
            for (int i = 0; i < 3; ++i) {
                if (!req.scriptDirty[i])
                    continue;
                if (i == 0) th.cyoa = req.scripts[i];
                else if (i == 1) th.events = req.scripts[i];
                else th.action = req.scripts[i];
            }
            if (th.type[0] == 3 && th.type[1] == 1) {
                th.amount = req.amount;
                th.loot = static_cast<quint8>(req.loot);
            } else if (th.type[0] == 3 && th.type[1] == 3) {
                th.chassis = req.chassis;
                th.chassis_max = req.chassisMax;
                th.engine = req.engine;
                th.engine_max = req.engineMax;
                th.armour = req.armour;
                th.armour_max = req.armourMax;
                th.speed = req.speed;
                th.speed_max = req.speedMax;
                th.repair = req.repair;
                th.mpg = req.mpg;
            }
        });
    }
}

void MainWindow::onTeleportToTarget(const QList<quint64> &addrs)
{
    if (m_selectedThingAddr == 0 || !isAttached()) {
        QMessageBox::information(this, tr("提示"), tr("请先设置中心实体"));
        return;
    }
    ThingData *target = thingByAddr(m_selectedThingAddr);
    if (!target) {
        QMessageBox::information(this, tr("提示"), tr("中心实体不存在"));
        return;
    }

    int count = 0;
    for (quint64 addr : addrs) {
        if (addr == m_selectedThingAddr) continue;
        m_gameData->modifyThing(addr, [&](ThingData &d) {
            d.vec3d[0][0] = target->vec3d[0][0];
            d.vec3d[0][1] = target->vec3d[0][1];
            d.vec3d[0][2] = target->vec3d[0][2];
            d.mapid = target->mapid;
        });
        ++count;
    }
    if (count > 0) {
        statusBar()->showMessage(QString(tr("已传送 %1 个实体至目标")).arg(count));
        //refreshEntityView();
    } else {
        statusBar()->showMessage(tr("未选择要传送的实体"));
    }
}

void MainWindow::onSwapEntityPositions(const QList<quint64> &addrs)
{
    if (!isAttached()) return;

    QList<ThingData*> entities;
    for (quint64 addr : addrs) {
        ThingData *th = thingByAddr(addr);
        if (th)
            entities.append(th);
    }
    if (entities.size() < 2) {
        QMessageBox::information(this, tr("提示"), tr("请至少选择两个实体"));
        return;
    }

    QVector<QVector<float>> positions;
    QVector<quint8> maps;
    for (ThingData *th : entities) {
        QVector<float> pos;
        pos.append(th->vec3d[0][0]);
        pos.append(th->vec3d[0][1]);
        pos.append(th->vec3d[0][2]);
        positions.append(pos);
        maps.append(th->mapid);
    }

    std::random_device rd;
    std::mt19937 g(rd());
    std::shuffle(positions.begin(), positions.end(), g);
    std::shuffle(maps.begin(), maps.end(), g);

    for (int k = 0; k < entities.size(); ++k) {
        m_gameData->modifyThing(entities[k]->addr, [&](ThingData &d) {
            d.vec3d[0][0] = positions[k][0];
            d.vec3d[0][1] = positions[k][1];
            d.vec3d[0][2] = positions[k][2];
            d.mapid = maps[k];
        });
    }

    statusBar()->showMessage(QString(tr("已随机交换 %1 个实体的位置")).arg(entities.size()));
    //refreshEntityView();
}

void MainWindow::onDestoryEntity(const QList<quint64> &addrs)
{
    if (!isAttached()) return;

    int count = 0;
    for (quint64 addr : addrs) {
        ThingData *th = thingByAddr(addr);
        if (!th) continue;
        if (m_memMgr->FreeThing(th->addr)) {
            th->id = 0;
            ++count;
        }
    }
    if (count > 0) {
        statusBar()->showMessage(QString(tr("已销毁 %1 个实体")).arg(count));
        //refreshEntityView();
    } else {
        statusBar()->showMessage(tr("销毁实体失败"));
    }
}

quint64 MainWindow::onSpawnEntity(uint type){
    if (type < 1 || type > 9 || !isAttached()) return -1;
    if (type == 1 && !m_memMgr->hasFunction(GameResolver::Function::FreeThing)) {
        statusBar()->showMessage(tr("此游戏构建未能识别实体释放函数，已禁用人类生成以避免留下未清理实体"));
        return -1;
    }

    quint64 thingPtr = 0;
    if (type == 1){
        thingPtr = m_memMgr->AllocateEntity(1);
        if (!thingPtr) {
            statusBar()->showMessage(tr("生成实体失败"));
            return -1;
        }
        quint32 charSlot = m_memMgr->AllocateCharacterSlot();
        if (!charSlot) {
            m_memMgr->FreeThing(thingPtr);
            statusBar()->showMessage(tr("生成实体失败: 角色池已满"));
            return -1;
        }
        if (!m_memMgr->Assigncharactertothing(thingPtr, charSlot)) {
            m_memMgr->FreeThing(thingPtr);
            statusBar()->showMessage(tr("生成实体失败: 无法绑定角色数据"));
            return -1;
        }
    }
    else if (type < 5){
        thingPtr = m_memMgr->AllocateEntity(type > 4 ? 3 : type);
    }else{
        thingPtr = m_memMgr->AllocateThing(type - 5);
    }
    if (thingPtr)
    {
        statusBar()->showMessage(tr("已生成实体"));
        //refreshEntityView();
    }else{
        statusBar()->showMessage(tr("生成实体失败"));
    }
    return thingPtr;
}

void MainWindow::onCloneEntity(const QList<quint64> &addrs){
    if (!isAttached()) return;

    int count = 0;
    for (quint64 addr : addrs) {
        ThingData *th = thingByAddr(addr);
        if (!th) continue;
        quint64 newThingPtr =  m_memMgr->AllocateEntity(th->type[0]);
        if (m_gameData->copyThing(th->addr, newThingPtr)) {
            ++count;
        }
    }
    if (count > 0) {
        statusBar()->showMessage(QString(tr("已克隆 %1 个实体")).arg(count));
        //refreshEntityView();
    } else {
        statusBar()->showMessage(tr("克隆实体失败"));
    }
}

void MainWindow::onSetAsPlayerEntity(quint64 addr){
    if (!addr || !isAttached()) return;
    ThingData cur = m_gameData->readThing(addr);
    if (m_memMgr->SetCurrentPlayerThing(cur.addr)){
        statusBar()->showMessage(tr("已设置为玩家实体"));
    }else{
        statusBar()->showMessage(tr("设置为玩家实体失败"));
    }
}

// ==================== 全局 ====================
void MainWindow::onMissionChanged()
{
    if (m_updatingUI || !isAttached()) return;

    QStandardItemModel *resM = static_cast<QStandardItemModel*>(ui->missionResourcetableView->model());
    for (int i = 0; i < resourceNames.length(); ++i) {
        bool ok;
        int v = resM->item(i, 1)->text().toInt(&ok);
        if (ok) m_missionCache.resource[i] = v;
    }

    QGridLayout *grid = qobject_cast<QGridLayout*>(ui->missionWeapon->layout());
    if (grid) {
        for (int i = 0; i < 15; ++i) {
            int r = i / 5, c = i % 5;
            QLayoutItem *li = grid->itemAtPosition(r, c);
            if (!li) continue;
            QWidget *cell = li->widget();
            if (!cell) continue;
            QSpinBox *sb = cell->findChild<QSpinBox*>();
            if (sb) m_missionCache.storage_slots[i][1] = sb->value();
        }
    }

    m_gameData->writeMission(m_missionCache);
}

void MainWindow::onCmdSend(){
    const QString line = ui->cmdplainTextEdit->text().trimmed();
    if (line.isEmpty())
        return;

    // 记录历史（连续重复不重复记）
    if (m_cmdHistory.isEmpty() || m_cmdHistory.last() != line)
        m_cmdHistory.append(line);
    m_cmdHistoryPos = static_cast<int>(m_cmdHistory.size());
    m_cmdHistoryDraft.clear();

    consoleAppend(QStringLiteral("> ") + line);

    if (consoleRunBuiltin(line)) {
        ui->cmdplainTextEdit->clear();
        return;
    }

    // 发送前校验失败时保留输入内容，附加后可直接回车重发
    if (!isAttached()) {
        consoleAppend(tr("未附加游戏，命令未发送（输入已保留）"), true);
        statusBar()->showMessage(tr("未附加游戏"), 4000);
        return;
    }
    if (!m_memMgr->hasFunction(GameResolver::Function::ScriptEvaluateStringSafe)) {
        consoleAppend(tr("当前构建未能识别脚本执行函数，命令未发送（输入已保留）"), true);
        return;
    }

    ui->cmdplainTextEdit->clear();
    if (m_memMgr->ScriptEvaluateStringSafe(line)) {
        consoleAppend(tr("已发送"));
        statusBar()->showMessage(tr("已发送命令"));
    } else {
        consoleAppend(tr("发送失败（脚本执行未成功）"), true);
        statusBar()->showMessage(tr("发送命令失败"));
    }
}

// ==================== 脚本控制台 ====================

void MainWindow::consoleAppend(const QString &text, bool error)
{
    ui->cmdLogplainTextEdit->appendPlainText(error ? QStringLiteral("[!] ") + text : text);
}

void MainWindow::consoleEnsureWords()
{
    if (!m_dfWordDir.isEmpty() && m_dfWords.scannedDir() != m_dfWordDir) {
        // 首次扫描要读取全部 .df 与 prog.exe 词表，可能耗时，统一在此显示等待光标
        QApplication::setOverrideCursor(Qt::WaitCursor);
        m_dfWords.rebuild(m_dfWordDir);
        QApplication::restoreOverrideCursor();
    }
}

void MainWindow::consoleHelp(const QString &keyword)
{
    consoleEnsureWords();

    if (keyword.isEmpty()) {
        consoleAppend(tr("DeathForth 脚本控制台"));
        consoleAppend(tr("  Enter 发送，↑/↓ 浏览历史，Tab 按前缀补全词名"));
        consoleAppend(tr("内置命令（以 / 开头，不会发给游戏）："));
        consoleAppend(tr("  /help [关键词]   检索 DeathForth 词，显示签名、文件与行号"));
        consoleAppend(tr("  /words [关键词]  只列出匹配的脚本词名"));
        consoleAppend(tr("  /native [关键词] 列出可直接调用的原生词（来自 prog.exe）"));
        consoleAppend(tr("  /history         显示本次会话发送过的命令"));
        consoleAppend(tr("  /clear           清空本输出区"));
        consoleAppend(tr("  /reload          重新扫描 .df 与 prog.exe，重建词索引（改脚本/重载 mod 后用）"));
        consoleAppend(tr("注意：脚本的打印输出仍显示在游戏自己的控制台里。"));
        if (m_dfWords.isEmpty()) {
            consoleAppend(tr("未找到 DeathForth 脚本或原生词（%1），只能使用内置命令。")
                              .arg(m_dfWordDir.isEmpty() ? tr("未附加游戏") : m_dfWordDir), true);
        } else {
            consoleAppend(tr("原生词：%1 个（prog.exe，可直接调用）；脚本词：%2 个（来自 %3 个 .df 文件）。")
                              .arg(m_dfWords.nativeCount())
                              .arg(m_dfWords.wordCount())
                              .arg(m_dfWords.fileCount()));
            consoleAppend(tr("脚本词只有在根命名空间里才能直接输入；blurb、事件等内部词输入后会报 not found，属正常现象。"));
            if (m_dfWordDir.isEmpty())
                consoleAppend(tr("未附加游戏：以上词索引缓存自上次附加，重新附加后会自动重建。"));
        }
        return;
    }

    const QStringList natives = m_dfWords.nativeSearch(keyword, 40);
    const QList<DfWord> hits = m_dfWords.search(keyword, 60);
    if (natives.isEmpty() && hits.isEmpty()) {
        consoleAppend(tr("没有匹配“%1”的词").arg(keyword), true);
        return;
    }

    if (!natives.isEmpty()) {
        consoleAppend(tr("原生词（可直接调用）："));
        for (const QString &name : natives)
            consoleAppend(QStringLiteral("  ") + name);
    }

    if (!hits.isEmpty()) {
        consoleAppend(tr("脚本词（.df；不在根命名空间时会报 not found）："));
        for (const DfWord &word : hits) {
            QString text = word.name;
            if (!word.signature.isEmpty())
                text += QStringLiteral("  ") + word.signature;
            text += QStringLiteral("    ") + word.file + QLatin1Char(':') + QString::number(word.line);
            consoleAppend(text);
            if (!word.doc.isEmpty())
                consoleAppend(QStringLiteral("    ") + word.doc);
        }
        if (hits.size() >= 60)
            consoleAppend(tr("（只显示前 60 条，请输入更具体的关键词）"));
    }
}

void MainWindow::consoleComplete()
{
    consoleEnsureWords();

    QString text = ui->cmdplainTextEdit->text();
    const int cursor = ui->cmdplainTextEdit->cursorPosition();
    int start = cursor;
    while (start > 0 && !text.at(start - 1).isSpace())
        --start;
    const QString prefix = text.mid(start, cursor - start);

    if (prefix.isEmpty()) {
        consoleAppend(tr("Tab 补全：请先输入词的前几个字符"));
        return;
    }

    QStringList matches;
    bool scriptOnly = false;
    if (prefix.startsWith(QLatin1Char('/'))) {
        // 斜杠前缀补全内置命令
        const QStringList builtins{QStringLiteral("/help"), QStringLiteral("/words"),
                                   QStringLiteral("/native"), QStringLiteral("/history"),
                                   QStringLiteral("/clear"), QStringLiteral("/reload")};
        for (const QString &builtin : builtins) {
            if (builtin.startsWith(prefix, Qt::CaseInsensitive))
                matches.append(builtin);
        }
    } else {
        // 优先补全可调用的原生词；没有时再退回脚本词
        matches = m_dfWords.nativeComplete(prefix);
        if (matches.isEmpty()) {
            matches = m_dfWords.complete(prefix);
            scriptOnly = !matches.isEmpty();
        }
    }
    if (matches.isEmpty()) {
        consoleAppend(tr("没有以“%1”开头的词").arg(prefix), true);
        return;
    }

    // 多候选时补到公共前缀；唯一候选时补全并追加空格
    QString insert;
    if (matches.size() == 1) {
        insert = matches.first() + QLatin1Char(' ');
    } else {
        QString common = matches.first();
        for (const QString &candidate : matches) {
            int i = 0;
            while (i < common.size() && i < candidate.size()
                   && common.at(i) == candidate.at(i))
                ++i;
            common.truncate(i);
        }
        if (common.size() > prefix.size())
            insert = common;
        QStringList names = matches.mid(0, 30);
        consoleAppend(tr("候选（%1）：%2%3")
                          .arg(matches.size())
                          .arg(names.join(QLatin1Char(' ')))
                          .arg(matches.size() > 30 ? QStringLiteral(" ...") : QString()));
    }

    if (!insert.isEmpty()) {
        // 用选区替换而不是 setText，保留撤销栈并把光标留在补全词末尾
        ui->cmdplainTextEdit->setSelection(start, cursor - start);
        ui->cmdplainTextEdit->insert(insert);
    }

    if (scriptOnly)
        consoleAppend(tr("以上为脚本词补全：只有根命名空间里的脚本词能直接输入，否则游戏会报 not found。"));
}

void MainWindow::consoleHistoryStep(int step)
{
    if (m_cmdHistory.isEmpty())
        return;

    const int count = static_cast<int>(m_cmdHistory.size());
    if (m_cmdHistoryPos == count)
        m_cmdHistoryDraft = ui->cmdplainTextEdit->text();

    const int pos = qBound(0, m_cmdHistoryPos + step, count);
    m_cmdHistoryPos = pos;

    if (pos == count)
        ui->cmdplainTextEdit->setText(m_cmdHistoryDraft);
    else
        ui->cmdplainTextEdit->setText(m_cmdHistory.at(pos));
    ui->cmdplainTextEdit->end(false);
}

bool MainWindow::consoleRunBuiltin(const QString &line)
{
    // 内置命令统一用 "/ + 字母或 ?" 前缀：游戏脚本里存在 words / clear 等同名词，
    // 无前缀一律原样发给游戏；单独的 "/" 或 "/ 2" 是 Forth 除法，不应被误吞。
    if (line.size() < 2 || line.at(0) != QLatin1Char('/')
        || !(line.at(1).isLetter() || line.at(1) == QLatin1Char('?')))
        return false;

    int sep = -1;
    for (int i = 0; i < line.size(); ++i) {
        if (line.at(i).isSpace()) {
            sep = i;
            break;
        }
    }
    const QString cmd = (sep > 0 ? line.left(sep) : line).mid(1).toLower();
    const QString arg = sep > 0 ? line.mid(sep + 1).trimmed() : QString();

    if (cmd == QLatin1String("help") || cmd == QLatin1String("?")) {
        consoleHelp(arg);
        return true;
    }
    if (cmd == QLatin1String("words")) {
        consoleEnsureWords();
        if (m_dfWords.wordCount() == 0) {
            consoleAppend(tr("没有脚本词：未附加游戏或未找到 .df 脚本"), true);
            return true;
        }
        const QList<DfWord> hits = m_dfWords.search(arg, 200);
        if (hits.isEmpty()) {
            consoleAppend(tr("没有匹配“%1”的词").arg(arg), true);
            return true;
        }
        QStringList names;
        for (const DfWord &word : hits)
            names.append(word.name);
        consoleAppend(names.join(QLatin1Char(' ')));
        if (hits.size() >= 200)
            consoleAppend(tr("（只显示前 200 个）"));
        return true;
    }
    if (cmd == QLatin1String("native")) {
        consoleEnsureWords();
        const QStringList names = m_dfWords.nativeSearch(arg, 200);
        if (names.isEmpty()) {
            consoleAppend(tr("没有匹配“%1”的原生词（未附加游戏或 prog.exe 未找到）").arg(arg), true);
            return true;
        }
        consoleAppend(names.join(QLatin1Char(' ')));
        if (names.size() >= 200)
            consoleAppend(tr("（只显示前 200 个）"));
        return true;
    }
    if (cmd == QLatin1String("history")) {
        if (m_cmdHistory.isEmpty()) {
            consoleAppend(tr("本次会话还没有发送过命令"));
            return true;
        }
        for (int i = 0; i < m_cmdHistory.size(); ++i)
            consoleAppend(QStringLiteral("%1  %2").arg(i + 1, 3).arg(m_cmdHistory.at(i)));
        return true;
    }
    if (cmd == QLatin1String("clear")) {
        ui->cmdLogplainTextEdit->clear();
        return true;
    }
    if (cmd == QLatin1String("reload")) {
        if (m_dfWordDir.isEmpty()) {
            consoleAppend(tr("未附加游戏，无法重建词索引"), true);
            return true;
        }
        QApplication::setOverrideCursor(Qt::WaitCursor);
        m_dfWords.rebuild(m_dfWordDir);
        QApplication::restoreOverrideCursor();
        consoleAppend(tr("词索引已重建：原生词 %1 个，脚本词 %2 个（来自 %3 个 .df 文件）。")
                          .arg(m_dfWords.nativeCount())
                          .arg(m_dfWords.wordCount())
                          .arg(m_dfWords.fileCount()));
        return true;
    }
    // 未知的斜杠命令不发给游戏，避免误触发脚本报错
    consoleAppend(tr("未知内置命令：/%1（输入 /help 查看）").arg(cmd), true);
    return true;
}

// ==================== 定时刷新 ====================
void MainWindow::onRefreshTimerChara()
{
    if (hasEditingFocus()) return;

    m_charCache = m_gameData->readAllCharacters();
    const auto playerCharSlots = m_gameData->readMissionStatePlayerChar();
    QSet<quint32> playerCharSlotSet;
    for (quint32 charSlot : playerCharSlots)
        if (charSlot > 0 && charSlot <= static_cast<quint32>(m_charCache.size()))
            playerCharSlotSet.insert(charSlot);

    // Team slots are authoritative even when a character's own ID field is zero.
    QList<QPair<QString,int>> charList;
    for (int i = 0; i < m_charCache.size(); ++i) {
        const bool teamMember = playerCharSlotSet.contains(static_cast<quint32>(i + 1));
        if (m_charCache[i].id[0] != 0 || teamMember) {
            QString displayName = m_charCache[i].name;
            if (displayName.trimmed().isEmpty())
                displayName = tr("角色 %1").arg(i + 1);
            if (teamMember)
                displayName += QStringLiteral(" ★");
            charList.append(qMakePair(displayName, i));
        }
    }

    int curCharIdx = selectedCharacterIndex();

    // Compare slot identities as well as count; a slot may be replaced without
    // changing the number of characters.
    bool rebuildCombo = ui->charaSelcomboBox->count() != charList.size();
    for (int i = 0; !rebuildCombo && i < charList.size(); ++i)
        rebuildCombo = ui->charaSelcomboBox->itemData(i).toInt() != charList[i].second;

    if (rebuildCombo) {
        m_updatingUI = true;
        ui->charaSelcomboBox->blockSignals(true);
        ui->charaSelcomboBox->clear();
        for (const auto &p : charList)
            ui->charaSelcomboBox->addItem(p.first, p.second);
        int selectedComboIndex = -1;
        for (int i = 0; i < ui->charaSelcomboBox->count(); ++i)
            if (ui->charaSelcomboBox->itemData(i).toInt() == curCharIdx) {
                selectedComboIndex = i;
                break;
            }
        if (selectedComboIndex < 0 && !charList.isEmpty())
            selectedComboIndex = 0;
        ui->charaSelcomboBox->setCurrentIndex(selectedComboIndex);
        ui->charaSelcomboBox->blockSignals(false);
        m_updatingUI = false;
    } else {
        // 槽位顺序未变时，只需更新名字文本。
        m_updatingUI = true;
        ui->charaSelcomboBox->blockSignals(true);
        for (const auto &p : charList) {
            for (int j = 0; j < ui->charaSelcomboBox->count(); ++j) {
                if (ui->charaSelcomboBox->itemData(j).toInt() == p.second) {
                    if (ui->charaSelcomboBox->itemText(j) != p.first)
                        ui->charaSelcomboBox->setItemText(j, p.first);
                    break;
                }
            }
        }
        ui->charaSelcomboBox->blockSignals(false);
        m_updatingUI = false;
    }

    curCharIdx = selectedCharacterIndex();
    if (curCharIdx >= 0 && curCharIdx < m_charCache.size())
        refreshCharacterData(curCharIdx);
}

void MainWindow::onRefreshTimerEntity()
{
    if (hasEditingFocus()) return;
    refreshEntityView();
}

void MainWindow::onRefreshTimerMission()
{
    if (hasEditingFocus()) return;

    m_missionCache = m_gameData->readMissionState();
    m_updatingUI = true;

    QStandardItemModel *resM = static_cast<QStandardItemModel*>(ui->missionResourcetableView->model());
    for (int i = 0; i < resourceNames.length(); ++i)
        resM->item(i, 1)->setText(QString::number(m_missionCache.resource[i]));

    QGridLayout *grid = qobject_cast<QGridLayout*>(ui->missionWeapon->layout());
    if (grid) {
        for (int i = 0; i < 15; ++i) {
            int r = i / 5, c = i % 5;
            QLayoutItem *li = grid->itemAtPosition(r, c);
            if (!li) continue;
            QWidget *cell = li->widget();
            if (!cell) continue;
            QPushButton *btn = cell->findChild<QPushButton*>();
            QSpinBox *sb = cell->findChild<QSpinBox*>();
            if (btn) {
                int wid = m_missionCache.storage_slots[i][0];
                btn->setText(wid > 0 && wid < m_weaponNames.size() ? m_weaponNames[wid] : tr("(空)"));
            }
            if (sb) sb->setValue(m_missionCache.storage_slots[i][1]);
        }
    }
    m_updatingUI = false;
}

void MainWindow::onRefreshTimer()
{
    if (!isAttached()) return;

    // 进程存活检测：目标进程已退出时自动分离，避免对已关闭进程做非法内存访问
    if (!m_memMgr->isProcessAlive()) {
        statusBar()->showMessage(tr("目标进程已退出，自动分离"));
        m_memMgr->detachProcess(); // 触发 processDetached 信号 → 停止刷新/禁用控件
        return;
    }

    switch (ui->tabWidget->currentIndex()) {
    case 0: onRefreshTimerChara(); break;
    case 1: onRefreshTimerEntity(); break;
    case 2: onRefreshTimerMission(); break;
    default: break;
    }
}

void MainWindow::refreshAll()
{
    if (!isAttached()) return;
    m_weaponInfos = m_gameData->readAllWeaponInfo();
    // 名称按武器索引对齐：武器池中可能有空洞（脚本/代码直接注册的武器），
    // 不能用列表位置代替索引，否则索引 287 这类武器会错位或丢失。
    m_weaponNames.clear();
    m_weaponNames.fill(QString(), m_gameData->maxWeapons());
    for (const WeaponInfo &weapon : m_weaponInfos) {
        if (weapon.index >= 0 && weapon.index < m_weaponNames.size())
            m_weaponNames[weapon.index] = weapon.name;
    }
    if (m_weaponInfos.isEmpty())
        m_weaponNames = m_gameData->readAllWeaponNames();
    onRefreshTimerChara();
    onRefreshTimerEntity();
    onRefreshTimerMission();
}

void MainWindow::onExportData()
{
    if (!isAttached()) {
        QMessageBox::information(this, tr("提示"), tr("请先附加游戏进程"));
        return;
    }

    const QString root = QFileDialog::getExistingDirectory(this, tr("选择导出目录"));
    if (root.isEmpty()) return;

    const QString folder = QDir(root).filePath(
        QStringLiteral("DR2C_Export_%1")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_hhmmss"))));
    if (!QDir().mkpath(folder)) {
        QMessageBox::warning(this, tr("导出失败"), tr("无法创建目录：%1").arg(folder));
        return;
    }

    auto cell = [](const QString &text) {
        QString value = text;
        value.replace('"', QStringLiteral("\"\""));
        if (value.contains(',') || value.contains('"') || value.contains('\n') || value.contains('\r'))
            return QStringLiteral("\"") + value + QStringLiteral("\"");
        return value;
    };
    auto hexAddr = [](quint64 addr) {
        return QStringLiteral("0x%1").arg(addr, 0, 16);
    };
    auto f3 = [](double v) { return QString::number(v, 'f', 3); };

    auto writeCsv = [&](const QString &fileName, const QStringList &header,
                        const QVector<QStringList> &rows) -> bool {
        QFile file(QDir(folder).filePath(fileName));
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            QMessageBox::warning(this, tr("导出失败"),
                                 tr("无法写入 %1：%2").arg(fileName, file.errorString()));
            return false;
        }
        QTextStream out(&file);
        out.setGenerateByteOrderMark(true);
        out << header.join(',') << "\r\n";
        for (const QStringList &row : rows)
            out << row.join(',') << "\r\n";
        return true;
    };

    // 角色
    QStringList charHeader{QStringLiteral("pool_index"), QStringLiteral("addr"),
                           QStringLiteral("id0"), QStringLiteral("id1"),
                           QStringLiteral("name"), QStringLiteral("perk"),
                           QStringLiteral("trait"), QStringLiteral("health"),
                           QStringLiteral("female"), QStringLiteral("pet"),
                           QStringLiteral("slot_count"), QStringLiteral("speed_bonus"),
                           QStringLiteral("mod_flags0"), QStringLiteral("mod_flags1")};
    for (const QString &n : statNames) {
        charHeader << QStringLiteral("stat_%1_known").arg(n)
                   << QStringLiteral("stat_%1_base").arg(n)
                   << QStringLiteral("stat_%1_temp").arg(n)
                   << QStringLiteral("stat_%1_bonus").arg(n);
    }
    for (const QString &n : resourceNames)
        charHeader << QStringLiteral("resource_%1").arg(n);
    for (int s = 0; s < 3; ++s) {
        charHeader << QStringLiteral("slot%1_weapon_id").arg(s)
                   << QStringLiteral("slot%1_count").arg(s)
                   << QStringLiteral("slot%1_lock").arg(s);
    }

    QVector<QStringList> charRows;
    for (int i = 0; i < m_charCache.size(); ++i) {
        const CharacterData &ch = m_charCache[i];
        if (ch.addr == 0 && ch.name.isEmpty()) continue;
        QStringList row;
        row << QString::number(i) << hexAddr(ch.addr)
            << QString::number(ch.id[0]) << QString::number(ch.id[1])
            << cell(ch.name) << cell(ch.perk) << cell(ch.trait)
            << QString::number(ch.health)
            << QString::number(ch.femalePet[0]) << QString::number(ch.femalePet[1])
            << QString::number(ch.slotCount) << f3(ch.speed_bonus)
            << QString::number(ch.mod_flags[0]) << QString::number(ch.mod_flags[1]);
        for (int k = 0; k < statNames.size(); ++k) {
            row << QString::number(ch.stats[0][k]) << QString::number(ch.stats[1][k])
                << QString::number(ch.stats[2][k]) << QString::number(ch.stats[3][k]);
        }
        for (int k = 0; k < resourceNames.size(); ++k)
            row << QString::number(ch.resource[k]);
        for (int s = 0; s < 3; ++s) {
            row << QString::number(ch.weaponslots[s][1])
                << QString::number(ch.weaponslots[s][0])
                << QString::number(ch.weaponslots[s][2]);
        }
        charRows << row;
    }

    // 武器
    QStringList weaponHeader{QStringLiteral("index"), QStringLiteral("name"),
                             QStringLiteral("sprite_id"), QStringLiteral("script_fire"),
                             QStringLiteral("cooldown"), QStringLiteral("power"),
                             QStringLiteral("knockback"), QStringLiteral("melee_extra_hits"),
                             QStringLiteral("melee_extra_chance"), QStringLiteral("melee_range"),
                             QStringLiteral("shot_power"), QStringLiteral("shot_knockback"),
                             QStringLiteral("bullet_rad"), QStringLiteral("boom_factor"),
                             QStringLiteral("shoot_thru"), QStringLiteral("shoot_thru_scale"),
                             QStringLiteral("reload"), QStringLiteral("ammo_max"),
                             QStringLiteral("revolver"), QStringLiteral("projectiles"),
                             QStringLiteral("shell_count"), QStringLiteral("effective_capacity"),
                             QStringLiteral("melee_interval"), QStringLiteral("melee_damage"),
                             QStringLiteral("melee_dps"), QStringLiteral("melee_group_dps"),
                             QStringLiteral("ranged_fire_interval"), QStringLiteral("reload_per_attack"),
                             QStringLiteral("ranged_damage"), QStringLiteral("ranged_dps"),
                             QStringLiteral("targeting"), QStringLiteral("gun_skill"),
                             QStringLiteral("lock_drift"), QStringLiteral("range_guess"),
                             QStringLiteral("range_cone"), QStringLiteral("range_aim_scale"),
                             QStringLiteral("skill_angle_range")};

    QVector<QStringList> weaponRows;
    constexpr double kBaseAttackInterval = 0.6;
    // 原生伤害 sub_45DAE0：每次命中 = floor(min(power × 随机 1~5, power_max))，
    // 普通弹丸 power_max 固定 5.0，所以单次命中最多 5 点；这里按 5 种掷值取整后求期望
    auto expectedHitDamage = [](double power) {
        double sum = 0.0;
        for (int roll = 1; roll <= 5; ++roll)
            sum += std::floor(std::min(power * roll, 5.0));
        return sum / 5.0;
    };
    constexpr double kMaxAttackInterval = 5.0;
    for (const WeaponInfo &w : m_weaponInfos) {
        const double meleeInterval =
            qBound(kBaseAttackInterval, static_cast<double>(w.cooldown), kMaxAttackInterval);
        const double expectedHits =
            1.0 + static_cast<double>(w.meleeExtraHits) * static_cast<double>(w.meleeExtraChance);
        const double meleeDamage = expectedHitDamage(static_cast<double>(w.power));
        const double meleeDps = meleeDamage / meleeInterval;
        const double groupDps = meleeDps * expectedHits;

        const int shells = qMax<int>(w.shellCount, 1);
        const int pellets = qMax<int>(w.projectiles, 1);
        const int capacity = w.revolver > 0 ? w.revolver : w.ammoMax;
        const double damagePerAttack =
            expectedHitDamage(static_cast<double>(w.shotPower)) * pellets * shells;
        const double reloadPerAttack = capacity > 0
            ? static_cast<double>(w.reload) * shells / capacity
            : static_cast<double>(w.reload) * shells;
        const double fireInterval = w.reload > 0.0f
            ? static_cast<double>(w.reload)
            : qMax(static_cast<double>(w.cooldown), kBaseAttackInterval);
        const double attackInterval = fireInterval + reloadPerAttack;
        const double rangedDps =
            attackInterval > 0.0001 ? damagePerAttack / attackInterval : 0.0;

        QStringList row;
        row << QString::number(w.index) << cell(w.name) << QString::number(w.spriteId)
            << (w.wielderHandler != 0 ? QStringLiteral("1") : QStringLiteral("0"))
            << f3(w.cooldown) << f3(w.power) << f3(w.knockback)
            << QString::number(w.meleeExtraHits) << f3(w.meleeExtraChance) << f3(w.meleeRange)
            << f3(w.shotPower) << f3(w.shotKnockback)
            << f3(w.bulletRad) << f3(w.boomFactor)
            << f3(w.shootThru) << f3(w.shootThruScale)
            << f3(w.reload) << QString::number(w.ammoMax) << QString::number(w.revolver)
            << QString::number(w.projectiles) << QString::number(w.shellCount)
            << QString::number(capacity) << f3(meleeInterval) << f3(meleeDamage)
            << f3(meleeDps) << f3(groupDps) << f3(fireInterval) << f3(reloadPerAttack)
            << f3(damagePerAttack) << f3(rangedDps)
            << QString::number(w.targeting) << QString::number(w.gunSkill)
            << f3(w.lockDrift) << f3(w.rangeGuess) << f3(w.rangeCone)
            << f3(w.rangeAimScale) << f3(w.skillAngleRange);
        weaponRows << row;
    }

    // 实体（当前快照）
    m_thingCache = m_gameData->readAllThings();
    QStringList thingHeader{QStringLiteral("pool_index"), QStringLiteral("addr"),
                            QStringLiteral("id"), QStringLiteral("type"),
                            QStringLiteral("subtype"), QStringLiteral("type_string"),
                            QStringLiteral("mapid"), QStringLiteral("layer"),
                            QStringLiteral("sprite_id"), QStringLiteral("pos_x"),
                            QStringLiteral("pos_y"), QStringLiteral("pos_z"),
                            QStringLiteral("vel_x"), QStringLiteral("vel_y"),
                            QStringLiteral("vel_z"), QStringLiteral("mass"),
                            QStringLiteral("friction"), QStringLiteral("bounce_friction"),
                            QStringLiteral("hitpoints"), QStringLiteral("amount"),
                            QStringLiteral("loot"), QStringLiteral("walkover"),
                            QStringLiteral("nocollide"), QStringLiteral("nopick"),
                            QStringLiteral("no_hit"), QStringLiteral("no_do_damage"),
                            QStringLiteral("ai_state"), QStringLiteral("glow"),
                            QStringLiteral("rad_z"), QStringLiteral("chassis"),
                            QStringLiteral("chassis_max"), QStringLiteral("engine"),
                            QStringLiteral("engine_max"), QStringLiteral("armour"),
                            QStringLiteral("armour_max"), QStringLiteral("speed"),
                            QStringLiteral("speed_max"), QStringLiteral("repair"),
                            QStringLiteral("mpg")};

    QVector<QStringList> thingRows;
    for (int i = 0; i < m_thingCache.size(); ++i) {
        const ThingData &th = m_thingCache[i];
        if (th.id == 0) continue;
        QStringList row;
        row << QString::number(i) << hexAddr(th.addr) << QString::number(th.id)
            << QString::number(th.type[0]) << QString::number(th.type[1])
            << cell(th.typeString) << QString::number(th.mapid) << QString::number(th.layer)
            << QString::number(th.spriteid)
            << f3(th.vec3d[0][0]) << f3(th.vec3d[0][1]) << f3(th.vec3d[0][2])
            << f3(th.vec3d[1][0]) << f3(th.vec3d[1][1]) << f3(th.vec3d[1][2])
            << f3(th.phy[0]) << f3(th.phy[1]) << f3(th.phy[2])
            << QString::number(th.hitpoints) << QString::number(th.amount)
            << QString::number(th.loot) << QString::number(th.walkover)
            << QString::number(th.nocollide) << QString::number(th.nopick)
            << QString::number(th.no_hit) << QString::number(th.no_do_damage)
            << QString::number(th.ai_state) << QString::number(th.glow) << f3(th.rad_z)
            << QString::number(th.chassis) << QString::number(th.chassis_max)
            << QString::number(th.engine) << QString::number(th.engine_max)
            << QString::number(th.armour) << QString::number(th.armour_max)
            << QString::number(th.speed) << QString::number(th.speed_max)
            << QString::number(th.repair) << f3(th.mpg);
        thingRows << row;
    }

    if (!writeCsv(QStringLiteral("characters.csv"), charHeader, charRows)) return;
    if (!writeCsv(QStringLiteral("weapons.csv"), weaponHeader, weaponRows)) return;
    if (!writeCsv(QStringLiteral("things.csv"), thingHeader, thingRows)) return;

    QMessageBox::information(
        this, tr("导出完成"),
        tr("已导出到：\n%1\n\n角色：%2 条\n武器：%3 条\n实体：%4 条")
            .arg(folder)
            .arg(charRows.size())
            .arg(weaponRows.size())
            .arg(thingRows.size()));
}