#ifndef DFWORDINDEX_H
#define DFWORDINDEX_H

#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QHash>
#include <QSet>

// DeathForth 词索引。
// 游戏脚本是 deathforth/*.df（普通文本，行式定义），控制台执行的就是 DeathForth 代码。
// 这里扫描 .df 收集词定义，用于控制台的 help 查询与 Tab 补全。
struct DfWord {
    QString name;      // 词名，如 spawncar、.spriteid!
    QString file;      // 相对游戏目录的路径
    int line = 0;      // 定义所在行号（1 起）
    QString signature; // 定义行里的签名，如 ( pitch -- ) 或 args( id )
    QString doc;       // 定义前紧邻的注释（单行）
    bool isConstant = false; // constant / enum 名，不是可直接调用的词
    bool isCyoaEntry = false; // cyoa: / cyoa-blank: / cyoa-interactee: 定义的 cyoa 入口脚本
    QStringList scope; // 定义时所在的最内层命名空间（根词表为空）
};

// 从 .df 用法里提取的脚本模板候选（词名 + 首次引用的文件/行号 + 引用处词表栈）
struct DfHandlerCandidate {
    QString name;
    QString file;
    int line = 0;
    QStringList scope; // 引用处的词表栈（如 cyoa / perkdef / map,regiondef），用于绑定和探测
};

class DfWordIndex
{
public:
    // 重新扫描游戏目录下的 deathforth 与 mods（两者都可能提供 .df）
    void rebuild(const QString &gameDir);

    bool isEmpty() const { return m_words.isEmpty() && m_natives.isEmpty(); }
    int wordCount() const { return static_cast<int>(m_words.size()); }
    int nativeCount() const { return static_cast<int>(m_natives.size()); }
    int fileCount() const { return m_fileCount; }
    QString scannedDir() const { return m_gameDir; }

    // 原生词：注册在 prog.exe 里的词，INTERPRET 中可以直接调用
    bool isNative(const QString &name) const { return m_nativeSet.contains(name); }
    QStringList nativeComplete(const QString &prefix, int limit = 60) const;
    QStringList nativeSearch(const QString &keyword, int limit = 60) const;

    // 按前缀补全（大小写不敏感，原生词优先，其后是脚本词）
    QStringList complete(const QString &prefix, int limit = 60) const;

    // 按关键词检索脚本词（子串匹配，大小写不敏感）
    QList<DfWord> search(const QString &keyword, int limit = 60) const;

    // 全部脚本词（已排序）与按词名查找
    const QVector<DfWord> &words() const { return m_words; }
    const DfWord *findWord(const QString &name) const;

    // cyoa: / cyoa-blank: / cyoa-interactee: 定义的入口脚本（无需 .cyoa! 引用即可作为 cyoa 模板）
    QList<DfWord> cyoaEntryDefinitions() const;

    // 该词在全部已扫描 .df（含 mod 与本体、未被覆盖跳过的除外）中的定义文件相对路径
    QStringList definitionFiles(const QString &name) const;

    // 脚本模板候选：槽位 0=cyoa 1=events 2=action 3=main_events，
    // 从 .df 里被绑定到对应字段（.cyoa! / .events! / .action! / .main_events!）的词提取
    QList<DfHandlerCandidate> handlerCandidates(int slot) const;

    // 同槽位下该词出现过的所有引用词表栈（mod 优先；用于探测时逐一尝试各作用域）
    QList<QStringList> handlerScopes(int slot, const QString &name) const;

    // 词作为脚本模板候选时记录的词表栈（用于“显示全部脚本词”时也生成带作用域的表达式）
    QStringList scopeForWord(const QString &name) const;

private:
    // priority：0=本体 deathforth/*.df，1=mods 下的覆盖/追加脚本（同名定义与引用优先 mod）
    void scanFile(const QString &path, const QString &rel, int priority);
    void addWord(const DfWord &word, int priority);
    void loadNativeWords(const QString &gameDir);

    QString m_gameDir;
    QVector<DfWord> m_words;
    QHash<QString, int> m_index;  // 词名 → m_words 下标
    QHash<QString, int> m_wordPriority; // 词名 → 定义来源优先级（mod 覆盖本体）
    QHash<QString, QStringList> m_definitionFiles; // 词名 → 全部定义文件相对路径
    int m_fileCount = 0;

    QStringList m_natives;       // prog.exe 中的原生词（已去重排序）
    QSet<QString> m_nativeSet;

    // 0=cyoa 1=events 2=action 3=main_events：脚本模板候选、来源优先级与全部引用词表栈
    QHash<QString, DfHandlerCandidate> m_handlerMaps[4];
    QHash<QString, int> m_handlerPriority[4];
    QHash<QString, QVector<QStringList>> m_handlerScopes[4];
};

#endif // DFWORDINDEX_H
