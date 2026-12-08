#ifndef DFWORDINDEX_H
#define DFWORDINDEX_H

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

private:
    void scanFile(const QString &path, const QString &gameDir);
    void addWord(const DfWord &word);
    void loadNativeWords(const QString &gameDir);

    QString m_gameDir;
    QVector<DfWord> m_words;
    QHash<QString, int> m_index; // 词名 → m_words 下标（同名只保留首个定义）
    int m_fileCount = 0;

    QStringList m_natives;       // prog.exe 中的原生词（已去重排序）
    QSet<QString> m_nativeSet;
};

#endif // DFWORDINDEX_H
