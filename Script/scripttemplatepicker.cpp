#include "scripttemplatepicker.h"

#include "dfwordindex.h"
#include "../Memory/gamedatareader.h"
#include "../Memory/memorymanager.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace {

// 还原引用处词表栈：foo{ bar{ ' word } }，根词表占位（空串）跳过
QString scopePrefix(const QStringList &scope)
{
    QString prefix;
    for (const QString &ns : scope) {
        if (!ns.isEmpty())
            prefix += ns + QStringLiteral("{ ");
    }
    return prefix;
}

QString scopeSuffix(const QStringList &scope)
{
    int depth = 0;
    for (const QString &ns : scope) {
        if (!ns.isEmpty())
            ++depth;
    }
    QString suffix;
    for (int i = 0; i < depth; ++i)
        suffix += QStringLiteral(" }");
    return suffix;
}

QString scopedWordExpr(const QStringList &scope, const QString &name)
{
    return scopePrefix(scope) + QStringLiteral("' ") + name + scopeSuffix(scope);
}

} // namespace

QString scriptTemplateSlotName(int slot)
{
    switch (slot) {
    case 0: return QStringLiteral("cyoa");
    case 1: return QStringLiteral("events");
    case 2: return QStringLiteral("action");
    case 3: return QStringLiteral("main_events");
    default: return QString();
    }
}

QString scriptTemplateSlotSetter(int slot)
{
    switch (slot) {
    case 0: return QStringLiteral(".cyoa!");
    case 1: return QStringLiteral(".events!");
    case 2: return QStringLiteral(".action!");
    case 3: return QStringLiteral(".main_events!");
    default: return QString();
    }
}

ScriptTemplateDialog::ScriptTemplateDialog(const DfWordIndex *index, int slot,
                                           const QString &slotName,
                                           const QVector<ScriptTemplateItem> &available,
                                           bool probed, QWidget *parent)
    : QDialog(parent)
    , m_index(index)
    , m_slot(slot)
    , m_slotName(slotName)
    , m_available(available)
    , m_probed(probed)
{
    setWindowTitle(tr("选择 %1 脚本模板").arg(m_slotName));
    resize(820, 560);
    auto *layout = new QVBoxLayout(this);

    auto *topLayout = new QHBoxLayout();
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(tr("搜索名称、说明、签名或来源文件..."));
    m_search->setClearButtonEnabled(true);
    topLayout->addWidget(m_search, 1);
    m_showAll = new QCheckBox(tr("显示全部脚本词"), this);
    m_showAll->setToolTip(tr("默认只列出经 find 探测在当前词表中可用、且脚本里用于 %1 槽位的模板；\n"
                             "勾选后列出从 .df 读取到的全部脚本词（不保证当前可用）。")
                              .arg(m_slotName));
    topLayout->addWidget(m_showAll);
    layout->addLayout(topLayout);

    m_list = new QTreeWidget(this);
    m_list->setColumnCount(4);
    m_list->setHeaderLabels({tr("脚本词"), tr("签名"), tr("说明"), tr("来源")});
    m_list->setRootIsDecorated(false);
    m_list->setAlternatingRowColors(true);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_list->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_list->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    layout->addWidget(m_list, 1);

    m_info = new QLabel(this);
    m_info->setWordWrap(true);
    layout->addWidget(m_info);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_okButton = buttons->button(QDialogButtonBox::Ok);
    if (m_okButton)
        m_okButton->setEnabled(false);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    connect(m_search, &QLineEdit::textChanged, this, [this]() { reload(); });
    connect(m_showAll, &QCheckBox::toggled, this, [this]() { reload(); });
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, [this]() {
        if (m_okButton)
            m_okButton->setEnabled(m_list->currentItem() != nullptr);
    });
    connect(m_list, &QTreeWidget::itemDoubleClicked, this,
            [this](QTreeWidgetItem *item, int) {
                if (item) {
                    m_list->setCurrentItem(item);
                    accept();
                }
            });
    reload();
}

QString ScriptTemplateDialog::selectedWord() const
{
    const QTreeWidgetItem *item = m_list->currentItem();
    return item ? item->data(0, Qt::UserRole).toString() : QString();
}

QString ScriptTemplateDialog::selectedExpr() const
{
    const QTreeWidgetItem *item = m_list->currentItem();
    return item ? item->data(0, Qt::UserRole + 1).toString() : QString();
}

void ScriptTemplateDialog::reload()
{
    const QString keyword = m_search->text().trimmed();
    QVector<ScriptTemplateItem> entries;
    const bool showAll = m_showAll->isChecked();
    if (showAll && m_index) {
        for (const DfWord &w : m_index->words()) {
            if (w.isConstant)
                continue;
            ScriptTemplateItem e;
            e.name = w.name;
            e.expr = scopedWordExpr(m_index->scopeForWord(w.name), w.name);
            e.signature = w.signature;
            e.doc = w.doc;
            if (!w.file.isEmpty())
                e.source = QStringLiteral("%1:%2").arg(w.file).arg(w.line);
            entries.append(e);
        }
    } else {
        entries = m_available;
    }

    m_list->clear();
    if (m_okButton)
        m_okButton->setEnabled(false);

    const int maxShown = 600;
    int shown = 0;
    for (const ScriptTemplateItem &e : entries) {
        if (!keyword.isEmpty()) {
            const QString hay = e.name + QLatin1Char('\n') + e.signature + QLatin1Char('\n')
                                + e.doc + QLatin1Char('\n') + e.source;
            if (!hay.contains(keyword, Qt::CaseInsensitive))
                continue;
        }
        if (shown >= maxShown)
            break;
        auto *item = new QTreeWidgetItem(m_list);
        item->setText(0, e.name);
        item->setText(1, e.signature);
        item->setText(2, e.doc);
        item->setText(3, e.source);
        item->setData(0, Qt::UserRole, e.name);
        item->setData(0, Qt::UserRole + 1, e.expr);
        ++shown;
    }

    QString info;
    if (showAll) {
        info = tr("正在显示从 .df 读取到的全部脚本词（未探测可用性）；"
                  "词不在当前词表时绑定会报 word not found。");
    } else if (m_probed) {
        info = tr("已用 find 探测当前词表：可用于 %1 槽位且脚本里实际使用的模板共 %2 个。")
                   .arg(m_slotName)
                   .arg(static_cast<int>(m_available.size()));
    } else {
        info = tr("未能探测当前词表（未找到宿主实体或脚本执行函数），"
                  "以下为脚本里用于 %1 槽位的静态候选。")
                   .arg(m_slotName);
    }
    if (shown == 0) {
        info += tr("  没有匹配项；可勾选“显示全部脚本词”或换关键词。");
    } else if (entries.size() > shown) {
        info += tr("  共 %1 项，仅显示前 %2 项，请输入关键词缩小范围。")
                    .arg(static_cast<int>(entries.size()))
                    .arg(shown);
    } else {
        info += tr("  当前显示 %1 项。").arg(shown);
    }
    m_info->setText(info);
}

ScriptTemplateProbeResult probeScriptTemplates(const DfWordIndex *wordIndex,
                                               int slot,
                                               MemoryManager *memMgr,
                                               GameDataReader *gameData,
                                               quint32 preferredThingId,
                                               quint64 preferredThingAddr)
{
    ScriptTemplateProbeResult result;
    if (!wordIndex)
        return result;

    QVector<ScriptTemplateItem> &available = result.available;
    auto addItem = [wordIndex, &available](const DfHandlerCandidate &c, const QString &expr) {
        ScriptTemplateItem item;
        item.name = c.name;
        item.expr = expr;
        if (const DfWord *w = wordIndex->findWord(c.name)) {
            item.signature = w->signature;
            item.doc = w->doc;
            if (!w->file.isEmpty())
                item.source = QStringLiteral("%1:%2").arg(w->file).arg(w->line);
        }
        if (item.source.isEmpty() && !c.file.isEmpty())
            item.source = QStringLiteral("%1:%2（引用处）").arg(c.file).arg(c.line);
        available.append(item);
    };

    const QList<DfHandlerCandidate> candidates = wordIndex->handlerCandidates(slot);

    // 选一个宿主实体，仅临时借用它的 amount 字段传递探测结果（结束还原）
    ThingData host;
    if (gameData && gameData->isAttached()) {
        const QList<ThingData> things = gameData->readAllThings();
        int fallback = -1;
        for (int i = 0; i < things.size(); ++i) {
            if (things.at(i).id == 0)
                continue;
            if (things.at(i).type[0] == 5) { // 优先家具，amount 通常无实际影响且相对稳定
                host = things.at(i);
                break;
            }
            if (fallback < 0 && things.at(i).type[0] != 3) // 避免借用拾取物/物品
                fallback = i;
        }
        if (host.id == 0 && fallback >= 0)
            host = things.at(fallback);
    }
    if (host.id == 0 && preferredThingId != 0 && preferredThingAddr != 0 && gameData) {
        ThingData t = gameData->readThing(preferredThingAddr);
        if (t.id != 0 && t.type[0] != 3)
            host = t;
    }
    if (host.id == 0 && preferredThingId != 0 && preferredThingAddr != 0 && gameData)
        host = gameData->readThing(preferredThingAddr);

    const bool canProbe = host.id != 0 && host.addr != 0 && memMgr && gameData
                          && memMgr->hasFunction(GameResolver::Function::ScriptEvaluateStringSafe);
    const qint32 savedAmount = host.amount;
    if (canProbe) {
        // 游戏内嵌 prelude 自带 exists?：find 成功返回 ( xt -1 ) 时由它清掉 xt 只留 1，
        // 失败留 0；因此探测命令在单次脚本执行后数据栈完全干净，也不含 compile-only 控制流。
        // 结果通过宿主实体的 #thing + .amount! 字段访问器读写（Forth 的 ! 不接受裸整数地址）。
        const qint32 kSanityMarker = 0x5A5A;
        const QString target = QStringLiteral("%1 #thing").arg(host.id);

        // 先用不依赖 find 的写值命令验证探测通道（脚本执行 + amount 写回）
        const QString sanity = QStringLiteral("0x 5a5a %1 .amount!").arg(target);
        result.probed = memMgr->ScriptEvaluateStringSafe(sanity)
                        && gameData->readThing(host.addr).amount == kSanityMarker;

        if (result.probed) {
            // 所有探测合并成少量批处理命令：每个候选把 exists? 的 1/0 移到对应位后，
            // 通过 #thing .amount@ / .amount! 读改写宿主 amount（每个探测自身数据栈收支平衡），
            // 避免每个候选都等一帧消息泵，也避免使用不接受裸整数地址的 !。
            struct ProbeAttempt {
                int candidate;
                int kind; // 0=引用处词表栈 1=根词表 2=cyoa 词表
                QStringList scope;
            };
            auto hasNamespace = [](const QStringList &scope) {
                for (const QString &ns : scope) {
                    if (!ns.isEmpty())
                        return true;
                }
                return false;
            };

            QList<ProbeAttempt> attempts;
            auto appendAttempt = [&attempts](int candidate, int kind,
                                             const QStringList &scope) {
                ProbeAttempt attempt;
                attempt.candidate = candidate;
                attempt.kind = kind;
                attempt.scope = scope;
                attempts.append(attempt);
            };
            for (int i = 0; i < candidates.size(); ++i) {
                const DfHandlerCandidate &c = candidates.at(i);
                appendAttempt(i, 0, c.scope);
                if (hasNamespace(c.scope))
                    appendAttempt(i, 1, QStringList());
                const bool cyoaOnly = c.scope.size() == 1
                                      && c.scope.at(0) == QStringLiteral("cyoa");
                if (slot == 0 && !cyoaOnly)
                    appendAttempt(i, 2, QStringList() << QStringLiteral("cyoa"));
            }

            QList<int> chosenKind;
            for (int i = 0; i < candidates.size(); ++i)
                chosenKind.append(-1);
            auto hostStillValid = [gameData, &host]() {
                return gameData->readThing(host.addr).id == host.id;
            };

            bool hostLost = false;
            const int kMaxAttemptsPerBatch = 10;
            const int kMaxBatchChars = 900;
            for (int start = 0; start < attempts.size();) {
                if (!hostStillValid()) { // 宿主实体被场景释放时停止探测，避免向失效实体写值报错
                    hostLost = true;
                    break;
                }
                int end = start;
                QString cmd = QStringLiteral("0 %1 .amount!").arg(target);
                while (end < attempts.size() && (end - start) < kMaxAttemptsPerBatch) {
                    const ProbeAttempt &a = attempts.at(end);
                    QString piece = scopePrefix(a.scope);
                    piece += QStringLiteral("\"%1\" exists? ").arg(candidates.at(a.candidate).name);
                    piece += scopeSuffix(a.scope);
                    piece += QStringLiteral(" %1 << ").arg(end - start);
                    piece += target;
                    piece += QStringLiteral(" .amount@ | ");
                    piece += target;
                    piece += QStringLiteral(" .amount!");
                    if (end > start && cmd.size() + 1 + piece.size() > kMaxBatchChars)
                        break;
                    cmd += QLatin1Char(' ');
                    cmd += piece;
                    ++end;
                }
                const int bits = end - start;
                const bool ran = memMgr->ScriptEvaluateStringSafe(cmd);
                quint32 mask = 0;
                if (ran) {
                    const ThingData curHost = gameData->readThing(host.addr);
                    if (curHost.id == host.id)
                        mask = static_cast<quint32>(curHost.amount);
                }
                for (int b = 0; b < bits; ++b) {
                    if ((mask & (1u << b)) == 0)
                        continue;
                    const ProbeAttempt &a = attempts.at(start + b);
                    if (chosenKind.at(a.candidate) < 0)
                        chosenKind[a.candidate] = a.kind;
                }
                start = end;
            }

            if (hostLost) {
                result.probed = false;
            } else {
                for (int i = 0; i < candidates.size(); ++i) {
                    const DfHandlerCandidate &c = candidates.at(i);
                    const int kind = chosenKind.at(i);
                    if (kind == 0)
                        addItem(c, scopedWordExpr(c.scope, c.name));
                    else if (kind == 1)
                        addItem(c, QStringLiteral("' %1").arg(c.name));
                    else if (kind == 2)
                        addItem(c, QStringLiteral("cyoa{ ' %1 }").arg(c.name));
                }
            }
        }
        const ThingData restoreHost = gameData->readThing(host.addr);
        if (restoreHost.id == host.id) {
            gameData->modifyThing(host.addr,
                                  [savedAmount](ThingData &th) { th.amount = savedAmount; });
        }
    }

    if (!result.probed) {
        // 无法探测时退回静态候选（表达式仍带上引用处词表栈），并在选择框里提示
        for (const DfHandlerCandidate &c : candidates)
            addItem(c, scopedWordExpr(c.scope, c.name));
    }
    return result;
}
