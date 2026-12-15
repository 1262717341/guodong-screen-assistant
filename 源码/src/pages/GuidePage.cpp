#include "pages/GuidePage.h"

#include "AdbManager.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTextBrowser>
#include <QVBoxLayout>

GuidePage::GuidePage(AdbManager *adb, QWidget *parent)
    : QWidget(parent)
    , m_adb(adb)
{
    buildUi();
}

void GuidePage::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(18, 14, 18, 16);
    root->setSpacing(12);

    auto *titleRow = new QHBoxLayout;
    auto *title = new QLabel(QStringLiteral("使用指南"));
    title->setObjectName("PageTitle");
    titleRow->addWidget(title);
    titleRow->addStretch();

    auto *devBtn = new QPushButton(QStringLiteral("打开手机的开发者选项"));
    connect(devBtn, &QPushButton::clicked, this, [this]() {
        if (m_serial.isEmpty())
            return;
        m_adb->shell(m_serial, QStringLiteral("am start -a android.settings.APPLICATION_DEVELOPMENT_SETTINGS"),
                     nullptr, 10000);
    });
    titleRow->addWidget(devBtn);
    root->addLayout(titleRow);

    m_browser = new QTextBrowser;
    m_browser->setOpenExternalLinks(false);
    m_browser->setHtml(QStringLiteral(R"HTML(
<style>
  body { color:#c8d2e2; font-size:13px; line-height:1.75; }
  h2 { color:#e7ecf5; font-size:16px; margin:14px 0 6px; }
  h3 { color:#8fb8ff; font-size:14px; margin:12px 0 4px; }
  code { background:#1a2029; color:#9ad1ff; padding:1px 5px; border-radius:4px; }
  li { margin:3px 0; }
  .tip { color:#8d99ad; }
</style>
<h2>1. 准备工作（只需一次）</h2>
<ul>
  <li>手机打开「设置 → 关于手机 → 版本号」，连续点击 7 次进入开发者模式。</li>
  <li>「开发者选项」里打开 <b>USB 调试</b>；小米/红米还需打开 <b>USB 安装</b> 与 <b>USB 调试（安全设置）</b>。</li>
  <li>用数据线连接电脑，手机弹出「允许 USB 调试吗？」时勾选「一律允许」并确定。</li>
  <li>本程序自带 adb，<b>不需要</b>单独安装 adb 或 Android SDK，也不会和系统里的 adb 抢端口。</li>
</ul>

<h2>2. 开始投屏</h2>
<ul>
  <li>左侧点「连接」，选中形如 <code>3c1cfd3e</code> 的设备，点「刷新」可重新扫描。</li>
  <li>在连接页的 <b>02 画面参数</b> 里选分辨率/码率/帧率，<b>03 附加设置</b> 里勾保持唤醒等，再点 <b>开始投屏</b>。</li>
  <li>首次启动会把 <code>scrcpy-server.jar</code> 推到手机并启动，正常约 2~5 秒出画面。</li>
  <li>参数在连接前选好，下次打开沿用上次的选择。</li>
</ul>

<h2>3. 操作方式</h2>
<ul>
  <li><b>鼠标左键</b>：点按 / 长按 / 拖动（等同手指）。<b>右键</b>：返回。</li>
  <li><b>滚轮</b>：上下滑动列表。</li>
  <li>投屏页左侧是控制栏（返回 / 主页 / 多任务 / 电源 / 音量 / 旋转 / 截屏…），也可点左侧「控制」进独立页。</li>
  <li><b>键盘</b>：直接在画面上打字即可；输入框支持中文长句，回车后以「粘贴」方式送入手机。</li>
  <li><b>剪贴板</b>：手机复制的内容会自动出现在输入框；Ctrl+V 可把电脑内容发到手机。</li>
  <li><b>快捷键</b>：<code>F11</code> 全屏、<code>Alt+I</code> 沉浸、<code>Esc</code> 退出全屏/沉浸、<code>Ctrl+R</code> 旋转手机、<code>Ctrl+S</code> 截屏、<code>Ctrl+V</code> 发送剪贴板。</li>
</ul>

<h2>4. 无线投屏</h2>
<ul>
  <li>先用 USB 连接并授权，在「无线连接」页点 <b>开启无线调试</b>（adb tcpip 5555）。</li>
  <li>拔掉数据线，确认手机与电脑在同一 Wi-Fi，点「连接」（地址形如 <code>192.168.1.23:5555</code>）。</li>
  <li>Android 11+ 也可用「无线调试 → 使用配对码配对」：填配对地址与 6 位码点「配对」。</li>
</ul>

<h2>5. 常见问题</h2>
<h3>设备列表为空 / unauthorized</h3>
<ul>
  <li>换一根支持数据传输的线，别用只能充电的线。</li>
  <li>手机解锁后在弹窗里点「允许」，或到开发者选项里「撤销 USB 调试授权」后重插。</li>
  <li>Windows 设备管理器若出现黄色感叹号，需要装手机厂商的 USB 驱动。</li>
</ul>
<h3>有画面但点击没反应</h3>
<ul>
  <li>小米/红米需要在开发者选项里打开「USB 调试（安全设置）」，否则无法注入触摸。</li>
</ul>
<h3>提示 scrcpy-server 已退出</h3>
<ul>
  <li>多为手机端安全软件拦截，重新插拔 USB 后再点开始；仍失败请查看日志面板的具体报错。</li>
</ul>
<h3>截图 / 文件保存在哪</h3>
<ul>
  <li>截图默认在「图片/scrcpy截图」，下载的文件用弹窗自行选择目录。</li>
</ul>
)HTML"));

    root->addWidget(m_browser, 1);
}

void GuidePage::setSerial(const QString &serial)
{
    m_serial = serial;
}
