#include "MainWindow.h"
#include "AdbManager.h"
#include "AppMeta.h"
#include "Icons.h"
#include "Settings.h"
#include "Theme.h"
#include "Version.h"

#include <QApplication>
#include <QAbstractScrollArea>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QIcon>
#include <QLibraryInfo>
#include <QLocale>
#include <QMutex>
#include <QTimer>
#include <QTranslator>
#include <QMessageLogContext>

#include <cstdlib>
#include <cstring>
#include <exception>

#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")

namespace {

QMutex g_logMutex;
QString g_logPath;

// ---------- 统一落盘 ----------
// GUI 程序没有控制台，qDebug/qWarning/qFatal 默认全部丢弃。
void writeLog(const QString &line)
{
    QMutexLocker lock(&g_logMutex);
    if (g_logPath.isEmpty())
        return;
    if (QFileInfo::exists(g_logPath) && QFileInfo(g_logPath).size() > 4 * 1024 * 1024)
        QFile::remove(g_logPath);
    QFile f(g_logPath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Append))
        f.write(line.toUtf8());
}

// QtMsgType 的真值是 Debug=0, Warning=1, Critical=2, Fatal=3, Info=4
void messageHandler(QtMsgType type, const QMessageLogContext &, const QString &msg)
{
    static const char *names[5] = {"debug", "warning", "critical", "fatal", "info"};
    const int idx = int(type);
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    writeLog(QStringLiteral("%1 [%2] %3\n")
                 .arg(stamp, QString::fromLatin1(idx >= 0 && idx < 5 ? names[idx] : "?"), msg));
    if (type == QtFatalMsg)
        writeLog(QStringLiteral("%1 ---- 致命错误，进程即将终止 ----\n").arg(stamp));
}

void terminateHandler()
{
    writeLog(QStringLiteral("%1 [fatal] std::terminate（未捕获异常）\n")
                 .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"))));
    std::abort();
}

// ---------- 崩溃现场捕获 ----------
// 硬崩溃（访问冲突、CFG 拦截、CRT fail-fast）完全绕开 Qt，只能靠这里留证据。
// 崩溃时堆可能已损坏，因此全程使用栈上缓冲 + Win32 API，不碰 QString/new。
char g_crash[32768];
int g_crashLen = 0;

void cAdd(const char *text)
{
    const int n = int(strlen(text));
    if (g_crashLen + n + 1 < int(sizeof(g_crash))) {
        memcpy(g_crash + g_crashLen, text, size_t(n) + 1);
        g_crashLen += n;
    }
}

void cAddHex(const char *label, unsigned long long v, bool newline = true)
{
    char tmp[128];
    _snprintf_s(tmp, sizeof(tmp), _TRUNCATE, "%s0x%llX%s", label, v, newline ? "\n" : "");
    cAdd(tmp);
}

void cAddNum(const char *label, unsigned long long v)
{
    char tmp[128];
    _snprintf_s(tmp, sizeof(tmp), _TRUNCATE, "%s%llu\n", label, v);
    cAdd(tmp);
}

void dumpStack(EXCEPTION_POINTERS *ep)
{
    const HANDLE proc = GetCurrentProcess();
    const HANDLE thread = GetCurrentThread();

    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_NO_PROMPTS);
    if (!SymInitialize(proc, nullptr, TRUE)) {
        cAdd("（SymInitialize 失败，无法符号化调用栈）\n");
        return;
    }

    CONTEXT ctx = *ep->ContextRecord;
    STACKFRAME64 frame = {};
    frame.AddrPC.Offset = ctx.Rip;
    frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrStack.Offset = ctx.Rsp;
    frame.AddrStack.Mode = AddrModeFlat;
    frame.AddrFrame.Offset = ctx.Rbp;
    frame.AddrFrame.Mode = AddrModeFlat;

    cAdd("---- 调用栈（由内到外）----\n");
    for (int depth = 0; depth < 32; ++depth) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, thread, &frame, &ctx, nullptr,
                         SymFunctionTableAccess64, SymGetModuleBase64, nullptr))
            break;
        if (!frame.AddrPC.Offset)
            break;

        char buf[sizeof(SYMBOL_INFO) + 512] = {};
        SYMBOL_INFO *sym = reinterpret_cast<SYMBOL_INFO *>(buf);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 508;

        char line[1024];
        DWORD64 disp = 0;
        DWORD lineDisp = 0;
        IMAGEHLP_LINE64 src = {};
        src.SizeOfStruct = sizeof(src);

        if (SymFromAddr(proc, frame.AddrPC.Offset, &disp, sym)) {
            if (SymGetLineFromAddr64(proc, frame.AddrPC.Offset, &lineDisp, &src))
                _snprintf_s(line, sizeof(line), _TRUNCATE, "  #%02d %s +0x%llX  (%s:%lu)\n", depth,
                            sym->Name, disp, src.FileName, src.LineNumber);
            else
                _snprintf_s(line, sizeof(line), _TRUNCATE, "  #%02d %s +0x%llX\n", depth, sym->Name, disp);
        } else {
            IMAGEHLP_MODULE64 mod = {};
            mod.SizeOfStruct = sizeof(mod);
            const char *modName = "?";
            if (SymGetModuleInfo64(proc, frame.AddrPC.Offset, &mod))
                modName = mod.ModuleName;
            _snprintf_s(line, sizeof(line), _TRUNCATE, "  #%02d [%s] 0x%llX\n", depth, modName,
                        frame.AddrPC.Offset);
        }
        cAdd(line);
    }
    cAdd("---- 栈结束 ----\n");
}

LONG WINAPI crashFilter(EXCEPTION_POINTERS *ep)
{
    const EXCEPTION_RECORD *er = ep ? ep->ExceptionRecord : nullptr;
    if (!er)
        return EXCEPTION_EXECUTE_HANDLER;

    cAdd("\n======== 崩溃 ========\n");
    cAddHex("异常码 ", er->ExceptionCode);
    cAddHex("出错地址 ", (unsigned long long)er->ExceptionAddress);
    if (er->NumberParameters > 0) {
        // 0xC0000409 = fail-fast：子码 2=栈检查失败 8=CFG 拦截 7=abort
        cAddNum("子码 ", (unsigned long long)er->ExceptionInformation[0]);
    }
    dumpStack(ep);

    char exePath[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    char *slash = strrchr(exePath, '\\');
    if (slash) {
        *(slash + 1) = 0;
        strcat_s(exePath, "logs\\crash.log");
        HANDLE fh = CreateFileA(exePath, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
        if (fh != INVALID_HANDLE_VALUE) {
            SetFilePointer(fh, 0, nullptr, FILE_END);
            DWORD written = 0;
            WriteFile(fh, g_crash, DWORD(g_crashLen), &written, nullptr);
            CloseHandle(fh);
        }
    }
    return EXCEPTION_EXECUTE_HANDLER;   // 交回系统，正常走 WER
}

// 参数框（下拉、数字框）不应该被鼠标滚轮改值：滚到「分辨率」「帧率」上滚一下
// 就把参数改掉太容易出事。这里把滚轮吞掉并转给外层滚动区，滚轮只滚页面。
class NoWheelGuard : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() != QEvent::Wheel)
            return false;
        auto *w = qobject_cast<QWidget *>(o);
        if (!w)
            return false;
        if (!qobject_cast<QComboBox *>(w) && !qobject_cast<QAbstractSpinBox *>(w))
            return false;
        for (QWidget *p = w->parentWidget(); p; p = p->parentWidget()) {
            if (auto *sa = qobject_cast<QAbstractScrollArea *>(p)) {
                QApplication::sendEvent(sa->viewport(), e);
                break;
            }
        }
        return true;
    }
};

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    // 界面固定中文：加载 Qt 自带中文翻译（输入框右键菜单、文件对话框、标准按钮等不再出现英文）
    QLocale::setDefault(QLocale(QLocale::Chinese, QLocale::China));
    {
        static QTranslator qtTr;
        const QStringList candidates = {
            QStringLiteral(":/translations/qtbase_zh_CN.qm"),
            QLibraryInfo::path(QLibraryInfo::TranslationsPath) + QStringLiteral("/qtbase_zh_CN.qm"),
            QCoreApplication::applicationDirPath() + QStringLiteral("/translations/qtbase_zh_CN.qm"),
            QCoreApplication::applicationDirPath() + QStringLiteral("/qtbase_zh_CN.qm"),
        };
        for (const QString &p : candidates) {
            if (QFile::exists(p) && qtTr.load(p)) {
                app.installTranslator(&qtTr);
                break;
            }
        }
    }
    app.installEventFilter(new NoWheelGuard(&app));
    app.setApplicationName(QStringLiteral("果冻投屏助手"));
    app.setOrganizationName(QStringLiteral("ScrcpyNative"));
    app.setApplicationVersion(QString::fromLatin1(AppInfo::kVersion));

    // 离线自检：从本地 APK 里抽启动图标，用来验证 ZIP 中央目录解析 + inflate
    // 用法：ScrcpyNative.exe --selftest-icon <某个.apk> <输出.png>
    {
        const QStringList args = QCoreApplication::arguments();
        if (args.size() >= 3 && args.at(1) == QLatin1String("--selftest-icon")) {
            const QImage icon = AppMeta::iconFromApkFile(args.at(2));
            if (icon.isNull())
                return 2;
            const QString out = args.size() >= 4 ? args.at(3) : QStringLiteral("icon-selftest.png");
            return icon.save(out, "PNG") ? 0 : 3;
        }
    }
    // 点 X 只是收进托盘，程序要继续跑；真正退出由「关闭程序」显式触发
    app.setQuitOnLastWindowClosed(false);
    {
        QIcon ico(QStringLiteral(":/icons/app.ico"));
        if (ico.isNull())
            ico = QIcon(QStringLiteral("assets/app.ico"));
        app.setWindowIcon(ico);
    }

    const QString logDir = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("logs"));
    QDir().mkpath(logDir);
    g_logPath = logDir + QStringLiteral("/app.log");
    qInstallMessageHandler(messageHandler);
    std::set_terminate(terminateHandler);
    SetUnhandledExceptionFilter(crashFilter);

    QFont f = app.font();
    f.setFamily(QStringLiteral("Microsoft YaHei UI"));
    f.setPointSizeF(9.5);
    app.setFont(f);

    Theme::apply(Settings::theme());
    // 早期版本把默认画质写成「原始 + 32Mbps」，先做一次性修正再建主窗口
    Settings::migrateQualityOnce();

    qInfo("==== 启动 v%s ====", AppInfo::kVersion);

    MainWindow w;
    w.show();
    w.handleStartupArgs(QCoreApplication::arguments());
    const int code = app.exec();
    // 真正退出（含托盘右键「关闭程序」）时把后台 adb server 一起结束，不留残留进程
    AdbManager::killServerBlocking();
    qInfo("==== 正常退出，代码 %d ====", code);
    return code;
}


