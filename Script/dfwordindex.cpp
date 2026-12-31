#include "dfwordindex.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <algorithm>
#include <cctype>
#include <cstring>

namespace {

// 取定义行里的括号签名，兼容 "( a b -- c )" 与 "args( id )"
QString signatureOf(const QString &line)
{
    const int open = line.indexOf(QLatin1Char('('));
    if (open < 0)
        return QString();
    const int close = line.indexOf(QLatin1Char(')'), open + 1);
    if (close < 0)
        return line.mid(open).trimmed();
    return line.mid(open, close - open + 1).trimmed();
}

// 去掉注释前缀并截断，避免把整行长注释塞进帮助输出
QString cleanDoc(const QString &comment)
{
    QString text = comment.trimmed();
    if (text.startsWith(QLatin1String("//")))
        text = text.mid(2);
    else if (!text.isEmpty() && text.at(0) == QLatin1Char('\\'))
        text = text.mid(1);
    text = text.trimmed();
    if (text.size() > 140)
        text = text.left(137) + QLatin1String("...");
    return text;
}

// 把文件相对路径归一成游戏资源里的逻辑路径（deathforth/...）：
// 本体脚本原样返回；mod 脚本取路径里 deathforth/ 起始的尾部（如
// mods/<id>/assets/dr2c/deathforth/base.df → deathforth/base.df），用于判断 mod 对本体文件的覆盖。
QString logicalDfPath(const QString &rel)
{
    QString norm = rel;
    norm.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (norm.startsWith(QLatin1String("deathforth/"), Qt::CaseInsensitive))
        return norm;
    const int pos = norm.indexOf(QLatin1String("/deathforth/"), 0, Qt::CaseInsensitive);
    if (pos >= 0)
        return norm.mid(pos + 1);
    return norm;
}

// 按空白切分（.df 里常用制表符，不能用简单 split(' ')）
QStringList fastTokens(const QString &line)
{
    QStringList tokens;
    int i = 0;
    while (i < line.size()) {
        while (i < line.size() && line.at(i).isSpace())
            ++i;
        const int start = i;
        while (i < line.size() && !line.at(i).isSpace())
            ++i;
        if (i > start)
            tokens.append(line.mid(start, i - start));
    }
    return tokens;
}

// 去掉块注释 (* ... *)、括号字符串 ($ ... $) 与行注释后保留代码 token
void stripBlocksAndParenStrings(const QString &line, bool &inBlockComment,
                                bool &inParenString, QString &out)
{
    out.clear();
    bool inQuote = false;
    int i = 0;
    while (i < line.size()) {
        if (inBlockComment) {
            const int end = line.indexOf(QLatin1String("*)"), i);
            if (end < 0)
                return;
            i = end + 2;
            inBlockComment = false;
            continue;
        }
        if (inParenString) {
            const int end = line.indexOf(QLatin1String("$)"), i);
            if (end < 0)
                return;
            i = end + 2;
            inParenString = false;
            continue;
        }
        const QChar c = line.at(i);
        if (c == QLatin1Char('"')) {
            inQuote = !inQuote;
            out.append(c);
            ++i;
            continue;
        }
        if (!inQuote) {
            if (c == QLatin1Char('/') && i + 1 < line.size()
                && line.at(i + 1) == QLatin1Char('/'))
                return;
            if (c == QLatin1Char('\\'))
                return;
            if (i + 1 < line.size()) {
                const QChar d = line.at(i + 1);
                if (c == QLatin1Char('(') && d == QLatin1Char('*')) {
                    inBlockComment = true;
                    i += 2;
                    continue;
                }
                if ((c == QLatin1Char('(') && d == QLatin1Char('$'))
                    || (c == QLatin1Char('$') && d == QLatin1Char('('))) {
                    inParenString = true;
                    i += 2;
                    continue;
                }
            }
        }
        out.append(c);
        ++i;
    }
}

QStringList codeTokens(const QString &line)
{
    QStringList tokens;
    QString cur;
    bool inString = false;
    for (int i = 0; i < line.size(); ++i) {
        const QChar c = line.at(i);
        if (inString) {
            if (c == QLatin1Char('"'))
                inString = false;
            continue;
        }
        if (c == QLatin1Char('"')) {
            inString = true;
            if (!cur.isEmpty()) {
                tokens.append(cur);
                cur.clear();
            }
            continue;
        }
        if (c.isSpace()) {
            if (!cur.isEmpty()) {
                tokens.append(cur);
                cur.clear();
            }
            continue;
        }
        cur.append(c);
    }
    if (!cur.isEmpty())
        tokens.append(cur);
    return tokens;
}

bool isVocabName(const QString &name)
{
    if (name.isEmpty())
        return false;
    const QChar first = name.at(0);
    if (!(first.isLetter() || first == QLatin1Char('_')))
        return false;
    for (int i = 1; i < name.size(); ++i) {
        const QChar c = name.at(i);
        if (!(c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-')
              || c == QLatin1Char('.')))
            return false;
    }
    return true;
}

// 定义作用域只需要最内层命名空间；栈顶为空占位（root{）时表示根词表
QStringList innermostScope(const QStringList &scope)
{
    if (scope.isEmpty() || scope.last().isEmpty())
        return QStringList();
    return QStringList() << scope.last();
}

struct ScopedRef {
    QString name;
    QStringList scope;
};

// 扫描一行：维护词表栈（namespace 开的 foo{ 与关闭 }），并提取当前位置的 "' 词" 引用
QList<ScopedRef> scanScopedTicks(const QString &codeLine, QStringList &vocStack)
{
    QList<ScopedRef> result;
    const QStringList tokens = codeTokens(codeLine);
    bool skipNext = false;
    for (int i = 0; i < tokens.size(); ++i) {
        const QString &tok = tokens.at(i);
        if (skipNext) {
            skipNext = false;
            continue;
        }
        if (tok == QLatin1String(":") || tok == QLatin1String("postpone")) {
            skipNext = true;
            continue;
        }
        if (tok == QLatin1String("'")) {
            if (i + 1 < tokens.size()) {
                QString w = tokens.at(i + 1);
                while (!w.isEmpty()) {
                    const QChar last = w.at(w.size() - 1);
                    if (last == QLatin1Char(';') || last == QLatin1Char(')')
                        || last == QLatin1Char('}'))
                        w.chop(1);
                    else
                        break;
                }
                if (!w.isEmpty() && !w.startsWith(QLatin1Char('('))) {
                    ScopedRef ref;
                    ref.name = w;
                    ref.scope = vocStack;
                    result.append(ref);
                }
            }
            skipNext = true;
            continue;
        }
        if (tok == QLatin1String("voc{")) {
            if (i + 1 < tokens.size()) {
                ++i;
                const QString &ns = tokens.at(i);
                if (!ns.isEmpty())
                    vocStack.append(ns);
            }
            continue;
        }
        if (tok == QLatin1String("namespace")) {
            if (i + 1 < tokens.size()) {
                ++i;
                const QString &ns = tokens.at(i);
                if (isVocabName(ns))
                    vocStack.append(ns);
            }
            continue;
        }
        if (tok == QLatin1String("root{")) {
            vocStack.append(QString()); // 根词表占位，保证配对的 } 能弹出
            continue;
        }
        if (tok.endsWith(QLatin1Char('{')) && tok.size() > 1) {
            const QString ns = tok.left(tok.size() - 1);
            if (isVocabName(ns)) {
                vocStack.append(ns);
                continue;
            }
        }
        if (tok.startsWith(QLatin1Char('}'))) {
            int closeCount = 0;
            while (closeCount < tok.size() && tok.at(closeCount) == QLatin1Char('}'))
                ++closeCount;
            while (closeCount-- > 0 && !vocStack.isEmpty())
                vocStack.removeLast();
            continue;
        }
    }
    return result;
}

// 判断 exe 字符串池里的一个字节串是否像 DeathForth 词名
bool isNativeName(const QByteArray &raw)
{
    if (raw.size() < 2 || raw.size() > 32)
        return false;
    for (char ch : raw) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x21 || c > 0x7e)
            return false;
        if (!std::isalnum(c)
            && !std::strchr("_.!?+*/@#$%<>=&|~^-,", ch))
            return false;
    }
    return true;
}

} // namespace

void DfWordIndex::rebuild(const QString &gameDir)
{
    m_words.clear();
    m_index.clear();
    m_wordPriority.clear();
    m_definitionFiles.clear();
    m_natives.clear();
    m_nativeSet.clear();
    for (auto &map : m_handlerMaps)
        map.clear();
    for (auto &map : m_handlerPriority)
        map.clear();
    for (auto &map : m_handlerScopes)
        map.clear();
    m_fileCount = 0;
    m_gameDir = gameDir;

    if (gameDir.isEmpty())
        return;

    loadNativeWords(gameDir);

    const QDir root(gameDir);
    // deathforth 是游戏脚本本体；mods 下的 .df 可能新增或按同路径覆盖本体脚本。
    // 先收集文件（固定排序），再跳过被 mod 覆盖的本体文件，避免旧定义/旧引用残留。
    struct DfFileEntry {
        QString path;
        QString rel;
        QString logical;
        int priority = 0; // 0=本体，1=mods
    };
    QVector<DfFileEntry> entries;
    for (const char *sub : {"deathforth", "mods"}) {
        const int priority = (QString::fromLatin1(sub) == QLatin1String("mods")) ? 1 : 0;
        const QString rootPath = root.filePath(QString::fromLatin1(sub));
        if (!QFileInfo(rootPath).isDir())
            continue;
        QDirIterator it(rootPath, QStringList() << QStringLiteral("*.df"), QDir::Files,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString file = it.next();
            const QString rel = root.relativeFilePath(file);
            DfFileEntry entry;
            entry.path = file;
            entry.rel = rel;
            entry.logical = logicalDfPath(rel);
            entry.priority = priority;
            entries.append(entry);
        }
    }
    QSet<QString> modOverridden;
    for (const DfFileEntry &entry : entries) {
        if (entry.priority > 0 && entry.logical.startsWith(QLatin1String("deathforth/"), Qt::CaseInsensitive))
            modOverridden.insert(entry.logical.toLower());
    }
    // 本体在前（保留原始注释与首个定义），mod 在后（同名定义/引用覆盖本体）；同层按路径排序保证稳定
    std::sort(entries.begin(), entries.end(), [](const DfFileEntry &a, const DfFileEntry &b) {
        if (a.priority != b.priority)
            return a.priority < b.priority;
        return a.rel.compare(b.rel, Qt::CaseInsensitive) < 0;
    });
    for (const DfFileEntry &entry : entries) {
        if (entry.priority == 0 && modOverridden.contains(entry.logical.toLower()))
            continue;
        scanFile(entry.path, entry.rel, entry.priority);
    }

    std::sort(m_words.begin(), m_words.end(), [](const DfWord &a, const DfWord &b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    m_index.clear();
    for (int i = 0; i < m_words.size(); ++i)
        m_index.insert(m_words.at(i).name, i);
}

void DfWordIndex::loadNativeWords(const QString &gameDir)
{
    QFile exe(QDir(gameDir).filePath(QStringLiteral("prog.exe")));
    if (!exe.open(QIODevice::ReadOnly))
        return;
    const QByteArray data = exe.readAll();
    if (data.isEmpty())
        return;

    // 从 exe 的字符串池里截取三段词名表：
    //   1) 引擎原语（:: :noname f! ...）
    //   2) 游戏原生词（last-thing ... spawn ...）
    //   3) 结构字段词（init sel wdup f! ... custom_retract）
    auto collect = [&](const QByteArray &start, const QByteArray &end) {
        int pos = data.indexOf(start);
        if (pos < 0)
            return;
        int stop = data.indexOf(end, pos);
        if (stop < 0)
            stop = data.size();

        const QByteArray zone = data.mid(pos, stop - pos);
        for (const QByteArray &raw : zone.split('\0')) {
            if (!isNativeName(raw))
                continue;
            const QString name = QString::fromLatin1(raw);
            if (m_nativeSet.contains(name))
                continue;
            m_nativeSet.insert(name);
            m_natives.append(name);
        }
    };

    static const char engineStart[] = "::\0:noname\0f!\0i!\0c!\0";
    static const char gameStart[] = "last-thing\0last-thing!\0list\0select\0spawn\0";
    static const char fieldStart[] = "init\0sel\0wdup\0f!\0f@\0";

    collect(QByteArray(engineStart, sizeof(engineStart) - 1),
            QByteArrayLiteral("word_strvariable"));
    collect(QByteArray(gameStart, sizeof(gameStart) - 1),
            QByteArrayLiteral(".wielded_score"));
    collect(QByteArray(fieldStart, sizeof(fieldStart) - 1),
            QByteArrayLiteral("script_weapon_config"));

    m_natives.sort(Qt::CaseInsensitive);
}

void DfWordIndex::scanFile(const QString &path, const QString &rel, int priority)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return;

    const QString text = QString::fromUtf8(file.readAll());
    if (text.isEmpty())
        return;
    ++m_fileCount;

    const QStringList lines = text.split(QLatin1Char('\n'));

    QString pendingDoc;
    QStringList vocStack; // 当前词表栈（namespace foo 的 foo{ 压栈，} 弹出）
    bool inBlockComment = false;
    bool inParenString = false;
    for (int i = 0; i < lines.size(); ++i) {
        const QString trimmed = lines.at(i).trimmed();
        if (trimmed.isEmpty()) {
            pendingDoc.clear();
            continue;
        }

        // 去掉块注释、括号字符串和行注释后再做作用域跟踪，避免注释里的括号干扰词表栈
        QString codeLine;
        stripBlocksAndParenStrings(lines.at(i), inBlockComment, inParenString, codeLine);
        const QString codeTrimmed = codeLine.trimmed();
        if (codeTrimmed.isEmpty()) {
            if (trimmed.startsWith(QLatin1Char('\\')) || trimmed.startsWith(QLatin1String("//")))
                pendingDoc = trimmed;
            else
                pendingDoc.clear();
            continue;
        }

        // 定义前紧邻的单行注释
        if (trimmed.startsWith(QLatin1Char('\\')) || trimmed.startsWith(QLatin1String("//"))) {
            pendingDoc = trimmed;
            continue;
        }

        // 行首的词表栈即本行定义词所在的最内层命名空间
        const QStringList definitionScope = innermostScope(vocStack);
        // 先按顺序更新词表栈并提取本行的 "' 词" 引用（带引用处的词表栈）
        const QList<ScopedRef> scopedRefs = scanScopedTicks(codeLine, vocStack);

        // 记录脚本模板候选：这一行把某个词绑定到了 cyoa / events / action / main_events
        if (!scopedRefs.isEmpty()) {
            struct HandlerMarker {
                const char *marker;
                int slot;
            };
            static const HandlerMarker markers[] = {
                {".cyoa!", 0}, {".events!", 1}, {".action!", 2}, {".main_events!", 3}
            };
            for (const HandlerMarker &hm : markers) {
                if (!codeLine.contains(QLatin1String(hm.marker)))
                    continue;
                auto &map = m_handlerMaps[hm.slot];
                auto &prioMap = m_handlerPriority[hm.slot];
                auto &scopeMap = m_handlerScopes[hm.slot];
                for (const ScopedRef &ref : scopedRefs) {
                    const int oldPriority = prioMap.value(ref.name, -1);
                    if (oldPriority < priority) {
                        // mod 引用覆盖本体引用；同优先级保留首个（固定排序后的首次出现）
                        DfHandlerCandidate candidate;
                        candidate.name = ref.name;
                        candidate.file = rel;
                        candidate.line = i + 1;
                        candidate.scope = ref.scope;
                        map.insert(ref.name, candidate);
                        prioMap.insert(ref.name, priority);
                        scopeMap.insert(ref.name, QVector<QStringList>() << ref.scope);
                    } else if (oldPriority == priority) {
                        QVector<QStringList> &scopes = scopeMap[ref.name];
                        if (!scopes.contains(ref.scope))
                            scopes.append(ref.scope);
                    }
                }
            }
        }

        // cyoa: / cyoa-blank: / cyoa-interactee: / cyoa-choice: / cyoa-bridge: 定义
        // （cyoa{ ... } 块里的交互词，不是普通 ":" 定义）
        QString cyoaPrefix;
        bool cyoaEntry = false;
        static const struct {
            const char *prefix;
            bool entry;
        } kCyoaPrefixes[] = {
            {"cyoa-interactee:", true},
            {"cyoa-choice:", false},
            {"cyoa-bridge:", false},
            {"cyoa-blank:", true},
            {"cyoa:", true},
        };
        for (const auto &cp : kCyoaPrefixes) {
            const QLatin1String p(cp.prefix);
            if (trimmed.startsWith(p)) {
                cyoaPrefix = p;
                cyoaEntry = cp.entry;
                break;
            }
        }
        if (!cyoaPrefix.isEmpty()) {
            int pos = cyoaPrefix.size();
            while (pos < trimmed.size() && trimmed.at(pos).isSpace())
                ++pos;
            int end = pos;
            while (end < trimmed.size() && !trimmed.at(end).isSpace()
                   && trimmed.at(end) != QLatin1Char(';') && trimmed.at(end) != QLatin1Char('(')) {
                ++end;
            }
            const QString name = trimmed.mid(pos, end - pos);
            if (!name.isEmpty() && !name.at(0).isDigit()) {
                DfWord word;
                word.name = name;
                word.file = rel;
                word.line = i + 1;
                word.signature = signatureOf(trimmed);
                word.doc = cleanDoc(pendingDoc);
                word.scope = definitionScope;
                word.isCyoaEntry = cyoaEntry;
                addWord(word, priority);
                if (cyoaEntry) {
                    // cyoa 入口脚本本身就是模板候选（很多雇佣/事件脚本通过 card-pair: 或 deck 数据引用，
                    // 不会出现 '.cyoa!' 文本，只靠 handler 引用提取会漏掉）
                    auto &map = m_handlerMaps[0];
                    auto &prioMap = m_handlerPriority[0];
                    auto &scopeMap = m_handlerScopes[0];
                    const int oldPriority = prioMap.value(name, -1);
                    if (oldPriority < priority) {
                        DfHandlerCandidate candidate;
                        candidate.name = name;
                        candidate.file = rel;
                        candidate.line = i + 1;
                        candidate.scope = definitionScope;
                        map.insert(name, candidate);
                        prioMap.insert(name, priority);
                        QVector<QStringList> &scopes = scopeMap[name];
                        if (!scopes.contains(definitionScope))
                            scopes.append(definitionScope);
                    } else if (oldPriority == priority) {
                        QVector<QStringList> &scopes = scopeMap[name];
                        if (!scopes.contains(definitionScope))
                            scopes.append(definitionScope);
                        if (!map.contains(name)) {
                            DfHandlerCandidate candidate;
                            candidate.name = name;
                            candidate.file = rel;
                            candidate.line = i + 1;
                            candidate.scope = definitionScope;
                            map.insert(name, candidate);
                        }
                    }
                }
            }
            pendingDoc.clear();
            continue;
        }

        // 词定义：": name ..."；":noname" 是匿名定义，跳过
        if (trimmed.startsWith(QLatin1Char(':')) && trimmed.size() > 2
            && !trimmed.startsWith(QLatin1String(":noname"))) {
            int pos = 1;
            while (pos < trimmed.size() && trimmed.at(pos).isSpace())
                ++pos;
            int end = pos;
            while (end < trimmed.size() && !trimmed.at(end).isSpace()
                   && trimmed.at(end) != QLatin1Char('(')
                   && trimmed.at(end) != QLatin1Char(';'))
                ++end;

            const QString name = trimmed.mid(pos, end - pos);
            if (!name.isEmpty()) {
                DfWord word;
                word.name = name;
                word.file = rel;
                word.line = i + 1;
                word.signature = signatureOf(trimmed);
                word.doc = cleanDoc(pendingDoc);
                word.scope = definitionScope;
                addWord(word, priority);
            }
            pendingDoc.clear();
            continue;
        }

        // 常量与枚举名也纳入索引，方便补全（在去掉注释/字符串后的代码行上判断，避免注释误收词）
        if (codeTrimmed.contains(QLatin1String("constant")) || codeTrimmed.contains(QLatin1String("enum"))) {
            const QStringList tokens = fastTokens(codeTrimmed);
            for (int t = 0; t < tokens.size(); ++t) {
                const QString &token = tokens.at(t);
                if (token == QLatin1String("constant")) {
                    if (t + 1 >= tokens.size())
                        continue;
                    const QString name = tokens.at(t + 1);
                    if (!isVocabName(name) || name.at(0).isDigit())
                        continue;
                    DfWord word;
                    word.name = name;
                    word.file = rel;
                    word.line = i + 1;
                    word.doc = cleanDoc(pendingDoc);
                    word.isConstant = true;
                    word.scope = definitionScope;
                    addWord(word, priority);
                } else if (token == QLatin1String("enum")) {
                    // enum 可连续定义多个名字，只收紧跟其后的合法词名
                    for (int n = t + 1; n < tokens.size(); ++n) {
                        const QString &name = tokens.at(n);
                        if (!isVocabName(name) || name.at(0).isDigit())
                            break;
                        DfWord word;
                        word.name = name;
                        word.file = rel;
                        word.line = i + 1;
                        word.doc = cleanDoc(pendingDoc);
                        word.isConstant = true;
                        word.scope = definitionScope;
                        addWord(word, priority);
                    }
                }
            }
        }
        pendingDoc.clear();
    }
}

void DfWordIndex::addWord(const DfWord &word, int priority)
{
    if (!word.isConstant && !word.file.isEmpty()) {
        QStringList &files = m_definitionFiles[word.name];
        if (!files.contains(word.file))
            files.append(word.file);
    }
    const auto it = m_index.constFind(word.name);
    if (it == m_index.constEnd()) {
        m_index.insert(word.name, static_cast<int>(m_words.size()));
        m_words.append(word);
        m_wordPriority.insert(word.name, priority);
        return;
    }
    // 同优先级保留首个定义（多数 .df 里后续只是重复声明，首个通常带注释）；
    // mod 定义（priority 更高）覆盖本体旧定义，mod 没写注释时沿用本体注释。
    const int index = it.value();
    const int oldPriority = m_wordPriority.value(word.name, 0);
    if (priority <= oldPriority)
        return;
    DfWord updated = word;
    if (updated.doc.isEmpty())
        updated.doc = m_words.at(index).doc;
    m_words[index] = updated;
    m_wordPriority.insert(word.name, priority);
}

QStringList DfWordIndex::nativeComplete(const QString &prefix, int limit) const
{
    QStringList result;
    if (prefix.isEmpty())
        return result;
    for (const QString &name : m_natives) {
        if (name.startsWith(prefix, Qt::CaseInsensitive)) {
            result.append(name);
            if (result.size() >= limit)
                break;
        }
    }
    return result;
}

QStringList DfWordIndex::nativeSearch(const QString &keyword, int limit) const
{
    QStringList result;
    for (const QString &name : m_natives) {
        if (keyword.isEmpty() || name.contains(keyword, Qt::CaseInsensitive)) {
            result.append(name);
            if (result.size() >= limit)
                break;
        }
    }
    return result;
}

QStringList DfWordIndex::complete(const QString &prefix, int limit) const
{
    // 原生词优先：它们一定能被 INTERPRET 调用
    QStringList result = nativeComplete(prefix, limit);
    if (prefix.isEmpty())
        return result;

    for (const DfWord &word : m_words) {
        if (result.size() >= limit)
            break;
        if (m_nativeSet.contains(word.name))
            continue;
        if (word.name.startsWith(prefix, Qt::CaseInsensitive))
            result.append(word.name);
    }
    return result;
}

const DfWord *DfWordIndex::findWord(const QString &name) const
{
    const auto it = m_index.constFind(name);
    if (it == m_index.constEnd())
        return nullptr;
    return &m_words.at(*it);
}

QList<DfWord> DfWordIndex::cyoaEntryDefinitions() const
{
    QList<DfWord> result;
    for (const DfWord &word : m_words) {
        if (word.isCyoaEntry)
            result.append(word);
    }
    return result;
}

QStringList DfWordIndex::definitionFiles(const QString &name) const
{
    return m_definitionFiles.value(name);
}

QList<DfHandlerCandidate> DfWordIndex::handlerCandidates(int slot) const
{
    QList<DfHandlerCandidate> result;
    if (slot < 0 || slot > 3)
        return result;
    for (const DfHandlerCandidate &c : m_handlerMaps[slot])
        result.append(c);
    std::sort(result.begin(), result.end(),
              [](const DfHandlerCandidate &a, const DfHandlerCandidate &b) {
                  return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
              });
    return result;
}

QList<QStringList> DfWordIndex::handlerScopes(int slot, const QString &name) const
{
    QList<QStringList> result;
    if (slot < 0 || slot > 3)
        return result;
    const auto it = m_handlerScopes[slot].constFind(name);
    if (it != m_handlerScopes[slot].constEnd()) {
        for (const QStringList &scope : it.value())
            result.append(scope);
    }
    return result;
}

QStringList DfWordIndex::scopeForWord(const QString &name) const
{
    // 优先用定义处最内层命名空间（比引用处的完整嵌套更稳定）
    if (const DfWord *w = findWord(name))
        return w->scope;
    for (int slot = 0; slot < 4; ++slot) {
        const auto it = m_handlerMaps[slot].constFind(name);
        if (it != m_handlerMaps[slot].constEnd())
            return it->scope;
    }
    return QStringList();
}

QList<DfWord> DfWordIndex::search(const QString &keyword, int limit) const
{
    QList<DfWord> result;
    if (keyword.isEmpty()) {
        for (const DfWord &word : m_words) {
            result.append(word);
            if (result.size() >= limit)
                break;
        }
        return result;
    }

    for (const DfWord &word : m_words) {
        if (word.name.contains(keyword, Qt::CaseInsensitive)) {
            result.append(word);
            if (result.size() >= limit)
                break;
        }
    }
    return result;
}
