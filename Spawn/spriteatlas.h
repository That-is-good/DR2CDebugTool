#ifndef SPRITEATLAS_H
#define SPRITEATLAS_H

#include <QString>
#include <QVector>
#include <QImage>
#include <QHash>
#include <QPixmap>

class MemoryManager;

// 一张游戏图集（精灵表）。cellW/cellH 为单帧尺寸，baseRva 是游戏内
// “该图集首帧全局编号”变量的 RVA（死亡之路用全局 spriteid 编号）。
struct SpriteSheet {
    QString title;      // 界面显示名
    QString file;       // 相对游戏目录的图片路径
    QString path;       // 绝对路径（运行时表匹配用，图片按需加载）
    int cellW = 16;
    int cellH = 16;
    quint32 baseRva = 0;
    quint32 baseId = 0; // 运行时读取
    int frames = 0;     // 文件尺寸推算出的帧数（图片未加载时也能用）
    QImage image;       // 运行时加载

    int columns() const { return cellW > 0 ? image.width() / cellW : 0; }
    int rows() const { return cellH > 0 ? image.height() / cellH : 0; }
    int frameCount() const { return frames > 0 ? frames : columns() * rows(); }
    bool loaded() const { return !image.isNull() || !path.isEmpty(); }
};

// 启动注册代码扫描出的图集信息（逻辑路径 → 单帧尺寸 → 首帧全局编号变量的 RVA）
struct SheetRegistration {
    QString file;
    int cellW = 0;
    int cellH = 0;
    quint32 baseRva = 0;
};

// 精灵图集访问：把 spriteid 换算为 (图集, 帧序号) 并裁剪出图像。
// 图集布局来自 prog.exe 启动时注册 gfx 精灵表的代码（逐帧等宽网格）。
class SpriteAtlas
{
public:
    explicit SpriteAtlas(MemoryManager *memMgr);

    void setGameDirectory(const QString &dir) { m_gameDir = dir; }
    QString gameDirectory() const { return m_gameDir; }

    // 读取各图集首帧编号并加载图片；游戏未附加或图片缺失时返回 false
    bool refresh();
    bool isReady() const { return m_ready; }
    QString lastError() const { return m_error; }
    // 本次 refresh() 中由运行时扫描确认的图集数量（0 表示回退到静态表）
    int scannedSheets() const { return m_scannedSheets; }
    // 是否在 refresh() 时拼装还原报告（调试用，默认关闭；由配置开关决定）
    void setBuildSheetReport(bool on) { m_buildReport = on; }
    // 运行时段落匹配报告（每段：id 区间 / 单元格 / 匹配到的 PNG / 校验通过率）
    QString sheetReport() const { return m_sheetReport; }

    const QVector<SpriteSheet> &sheets() const { return m_sheets; }

    bool locate(quint32 spriteId, int *sheetIndex, int *frameIndex) const;
    QPixmap pixmap(quint32 spriteId, int boxSize) const;
    // 原始帧图像（已按 alpha 二次裁剪，空帧/未知 id 返回空 QImage），不带棋盘格背景
    QImage spriteImage(quint32 spriteId) const;
    // 图集完整单元格（不裁剪透明边距，保持游戏图块里的原始摆放位置）。
    // 用于地图图块/障碍物：游戏绘制图层时是按完整帧原尺寸居中绘制的。
    QImage cellImage(quint32 spriteId, QString *sheetFile = nullptr) const;
    QString describe(quint32 spriteId) const;

    static QImage frameImage(const SpriteSheet &sheet, int frameIndex);

private:
    // 按运行时精灵表还原“每个连续 id 段对应哪个 PNG”，成功时填充 m_sheets；
    // scanned 是启动代码扫描结果，用于覆盖静态表项（含整格图块）的单元格尺寸与 baseRva。
    bool buildRuntimeSheets(const QVector<SheetRegistration> &scanned);
    void loadSheetImage(int sheetIndex) const;

    MemoryManager *m_memMgr;
    QString m_gameDir;
    QString m_error;
    QString m_sheetReport;
    bool m_ready = false;
    bool m_buildReport = false;
    int m_scannedSheets = 0;
    mutable QVector<SpriteSheet> m_sheets;
    mutable QHash<quint64, QPixmap> m_cache;
};

#endif // SPRITEATLAS_H
