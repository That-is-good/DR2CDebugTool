#include "scripttemplatepicker.h"

#include "dfwordindex.h"
#include "../Memory/memorymanager.h"

#include <algorithm>

#include <QBrush>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSet>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace {

// 去掉根词表占位（空串），保留外层→内层顺序
QStringList normalizeScope(const QStringList &scope)
{
    QStringList result;
    for (const QString &ns : scope) {
        if (!ns.isEmpty())
            result.append(ns);
    }
    return result;
}

void appendUniqueScope(QVector<QStringList> *paths, const QStringList &raw)
{
    if (!paths)
        return;
    const QStringList norm = normalizeScope(raw);
    if (!paths->contains(norm))
        paths->append(norm);
}

// 引用处记录的所有词表栈路径（外层→内层）
QVector<QStringList> referenceScopePaths(const DfWordIndex *wordIndex, int slot,
                                         const QString &word)
{
    QVector<QStringList> paths;
    if (!wordIndex)
        return paths;
    for (const QStringList &raw : wordIndex->handlerScopes(slot, word))
        appendUniqueScope(&paths, raw);
    for (const DfHandlerCandidate &c : wordIndex->handlerCandidates(slot)) {
        if (c.name == word)
            appendUniqueScope(&paths, c.scope);
    }
    return paths;
}

bool lookupWordByPaths(MemoryManager *memMgr, const QString &word,
                       const QVector<QStringList> &paths,
                       ScriptWordLookupResult *out)
{
    if (out)
        *out = ScriptWordLookupResult();
    if (!memMgr || word.isEmpty())
        return false;

    QVector<ScriptWordLookupQuery> queries;
    queries.reserve(paths.size());
    for (const QStringList &path : paths) {
        ScriptWordLookupQuery query;
        query.word = word;
        query.scopes = path;
        queries.append(query);
    }
    if (queries.isEmpty()) {
        ScriptWordLookupQuery query;
        query.word = word;
        queries.append(query);
    }

    QVector<ScriptWordLookupResult> results;
    if (!memMgr->lookupScriptWords(queries, &results) || results.size() != queries.size())
        return false;
    for (const ScriptWordLookupResult &result : results) {
        if (result.found && result.xt != 0) {
            if (out)
                *out = result;
            return true;
        }
    }
    return true;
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
    m_showAll->setToolTip(tr("默认只列出当前游戏词典中实际存在、且脚本里用于 %1 槽位的模板；\n"
                             "勾选后列出从 .df 读取到的全部脚本词（仅浏览），\n"
                             "选中后直接查询游戏词典得到脚本字 xt，未加载的词不可绑定。")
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
        item->setText(3, e.source + ((m_probed && !showAll && !e.loaded)
                                     ? tr("（未加载）") : QString()));
        item->setData(0, Qt::UserRole, e.name);
        if (m_probed && !showAll && !e.loaded) {
            for (int col = 0; col < 4; ++col)
                item->setForeground(col, QBrush(Qt::gray));
        }
        ++shown;
    }

    QString info;
    if (showAll) {
        info = tr("正在显示从 .df 读取到的全部脚本词（仅浏览）；选中后直接查询当前游戏词典"
                  "得到 xt，未加载的词经确认后会加载来源脚本并绑定。");
    } else if (m_probed) {
        int loadedCount = 0;
        for (const ScriptTemplateItem &e : m_available) {
            if (e.loaded)
                ++loadedCount;
        }
        info = tr("已查询当前游戏词典：%1 槽位模板共 %2 个（已加载 %3，未加载 %4）。"
                  "未加载项选中后会询问是否加载来源脚本。")
                   .arg(m_slotName)
                   .arg(static_cast<int>(m_available.size()))
                   .arg(loadedCount)
                   .arg(static_cast<int>(m_available.size()) - loadedCount);
    } else {
        info = tr("无法查询当前游戏词典（未附加或 Agent 词典布局未识别），"
                  "以下为脚本里用于 %1 槽位的静态候选（仅浏览，不可确认绑定）。")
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
                                               MemoryManager *memMgr)
{
    ScriptTemplateProbeResult result;
    if (!wordIndex || !memMgr)
        return result;

    // 候选按词名去重：handler 引用 + cyoa 入口定义（cyoa: / cyoa-blank: / cyoa-interactee:）
    struct CandidateRef {
        QString name;
        QString file;
        int line = 0;
    };
    QVector<CandidateRef> candidates;
    QSet<QString> seen;
    for (const DfHandlerCandidate &c : wordIndex->handlerCandidates(slot)) {
        if (seen.contains(c.name))
            continue;
        seen.insert(c.name);
        candidates.append({c.name, c.file, c.line});
    }
    if (slot == 0) {
        for (const DfWord &w : wordIndex->cyoaEntryDefinitions()) {
            if (seen.contains(w.name))
                continue;
            seen.insert(w.name);
            candidates.append({w.name, w.file, w.line});
        }
    }

    auto makeItem = [wordIndex](const CandidateRef &c, bool loaded) {
        ScriptTemplateItem item;
        item.name = c.name;
        item.loaded = loaded;
        if (const DfWord *w = wordIndex->findWord(c.name)) {
            item.signature = w->signature;
            item.doc = w->doc;
            if (!w->file.isEmpty())
                item.source = QStringLiteral("%1:%2").arg(w->file).arg(w->line);
        }
        if (item.source.isEmpty() && !c.file.isEmpty())
            item.source = QStringLiteral("%1:%2").arg(c.file).arg(c.line);
        return item;
    };

    // 为每个候选展开引用处词表栈查询，一次性批量查询游戏词典
    QVector<ScriptWordLookupQuery> queries;
    QVector<int> queryCandidate;
    for (int i = 0; i < candidates.size(); ++i) {
        const CandidateRef &c = candidates.at(i);
        QVector<QStringList> paths = referenceScopePaths(wordIndex, slot, c.name);
        // 同时把定义处命名空间作为候选作用域：词典存在该定义即可直接绑定其 xt
        if (const DfWord *w = wordIndex->findWord(c.name))
            appendUniqueScope(&paths, w->scope);
        if (paths.isEmpty())
            paths.append(QStringList());
        for (const QStringList &path : paths) {
            ScriptWordLookupQuery query;
            query.word = c.name;
            query.scopes = path;
            queries.append(query);
            queryCandidate.append(i);
        }
    }

    QVector<ScriptWordLookupResult> results;
    const bool lookupOk = memMgr->lookupScriptWords(queries, &results)
                          && results.size() == queries.size();
    if (!lookupOk) {
        // 词典查询不可用时只给出静态候选（probed=false，界面会提示未确认）
        for (const CandidateRef &c : candidates)
            result.available.append(makeItem(c, false));
        return result;
    }

    result.probed = true;
    QSet<int> loadedCandidates;
    for (int i = 0; i < results.size(); ++i) {
        if (results.at(i).found && results.at(i).xt != 0)
            loadedCandidates.insert(queryCandidate.at(i));
    }
    // 已加载与未加载候选都返回并标明状态；未加载项在选中绑定时可加载来源脚本
    for (int i = 0; i < candidates.size(); ++i)
        result.available.append(makeItem(candidates.at(i), loadedCandidates.contains(i)));
    return result;
}

quint32 resolveScriptWordXt(const DfWordIndex *wordIndex, int slot, const QString &word,
                            MemoryManager *memMgr)
{
    if (word.trimmed().isEmpty() || !memMgr)
        return 0;
    const QString target = word.trimmed();

    QVector<QStringList> paths;
    auto addPath = [&paths](const QStringList &raw) { appendUniqueScope(&paths, raw); };

    const DfWord *dw = wordIndex ? wordIndex->findWord(target) : nullptr;
    if (dw) {
        addPath(dw->scope);
        addPath(wordIndex->scopeForWord(target));
    }
    if (slot >= 0 && slot <= 3) {
        for (const QStringList &raw : referenceScopePaths(wordIndex, slot, target))
            addPath(raw);
    }
    for (int s = 0; s < 4; ++s) {
        if (s == slot)
            continue;
        for (const QStringList &raw : referenceScopePaths(wordIndex, s, target))
            addPath(raw);
    }
    addPath(QStringList() << QStringLiteral("cyoa"));
    addPath(QStringList()); // 根词表

    ScriptWordLookupResult found;
    if (!lookupWordByPaths(memMgr, target, paths, &found))
        return 0;
    return found.found ? found.xt : 0;
}

quint32 resolveScriptWordXtWithLoad(const DfWordIndex *wordIndex, int slot, const QString &word,
                                    MemoryManager *memMgr, QWidget *parent)
{
    const QString target = word.trimmed();
    if (target.isEmpty() || !memMgr)
        return 0;

    quint32 xt = resolveScriptWordXt(wordIndex, slot, target, memMgr);
    if (xt != 0)
        return xt;
    if (!wordIndex)
        return 0;

    if (memMgr->gameLayout().scriptVmRva == 0 || memMgr->gameLayout().scriptLookupRva == 0) {
        QMessageBox::warning(parent, QObject::tr("无法解析脚本词"),
                             QObject::tr("当前游戏词典查询不可用（未附加或 Agent 未识别词典布局），"
                                         "无法确认或绑定脚本词“%1”。").arg(target));
        return 0;
    }

    // 未加载词没有 xt：只能先编译它所属的 .df；同名词可能来自多个文件（mod/本体/测试区域），
    // 优先尝试体积较小、较简单的来源文件，避免直接加载带复杂依赖的包装文件。
    QVector<QPair<qint64, QString>> sourceFiles;
    QSet<QString> seen;
    for (const QString &rel : wordIndex->definitionFiles(target)) {
        if (rel.isEmpty() || seen.contains(rel))
            continue;
        seen.insert(rel);
        const QString fullPath = QDir(wordIndex->scannedDir()).filePath(rel);
        const QFileInfo info(fullPath);
        if (!info.isFile() || info.size() <= 0)
            continue;
        sourceFiles.append({info.size(), rel});
    }
    std::sort(sourceFiles.begin(), sourceFiles.end(),
              [](const QPair<qint64, QString> &a, const QPair<qint64, QString> &b) {
                  return a.first < b.first;
              });
    if (sourceFiles.isEmpty()) {
        QMessageBox::warning(parent, QObject::tr("无法加载脚本"),
                             QObject::tr("当前游戏词典中找不到脚本词“%1”，"
                                         "且 .df 索引里没有可用的来源文件。")
                                 .arg(target));
        return 0;
    }

    QStringList shown;
    for (int i = 0; i < sourceFiles.size() && i < 4; ++i)
        shown.append(sourceFiles.at(i).second);
    if (sourceFiles.size() > 4) {
        shown.append(QObject::tr("… 等共 %1 个文件")
                         .arg(static_cast<int>(sourceFiles.size())));
    }

    const auto reply = QMessageBox::question(
        parent, QObject::tr("加载来源脚本"),
        QObject::tr("当前游戏词典中尚未加载脚本词“%1”。\n将尝试加载其来源 .df 并绑定：\n%2\n\n"
                    "注意：加载会像游戏正常读取脚本一样编译文件并执行其顶层定义，"
                    "可能产生副作用（新增词典词条/注册数据）。是否继续？")
            .arg(target, shown.join(QLatin1Char('\n'))),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (reply != QMessageBox::Yes)
        return 0;

    for (const auto &candidate : sourceFiles) {
        const QString fullPath = QDir(wordIndex->scannedDir()).filePath(candidate.second);
        QFile file(fullPath);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QByteArray raw = file.readAll();
        file.close();
        if (raw.isEmpty())
            continue;
        // 交给游戏自身的脚本编译器加载该 .df；随后仍用原生词典查词取 xt
        memMgr->ScriptEvaluateStringSafe(QString::fromUtf8(raw));
        xt = resolveScriptWordXt(wordIndex, slot, target, memMgr);
        if (xt != 0)
            return xt;
    }

    QMessageBox::warning(parent, QObject::tr("加载脚本失败"),
                         QObject::tr("已尝试加载脚本词“%1”的来源文件，"
                                     "但当前游戏词典中仍未找到该词。\n"
                                     "可能文件依赖其他未加载脚本，或加载时顶层代码报错；"
                                     "请查看游戏控制台输出后先加载依赖。").arg(target));
    return 0;
}
