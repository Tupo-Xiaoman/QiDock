#pragma once
#include "glass.h"
#include <functional>

enum class PanelKind { Start, Search, Quick, Calendar };

// 面板只持有本次打开时的副本。输入、焦点和按钮调用仍走 Win32 标准控件。
class Panels {
public:
    using Native = std::function<void(PanelKind)>;
    using Open = std::function<void(const AppInfo&)>;
    Panels(Native native, Open open);
    ~Panels();
    bool Toggle(PanelKind kind, POINT anchor, const MonitorInfo& monitor, Look look, const vector<AppInfo>& desktop);
    void Dismiss();
    void Refresh(PanelKind kind);
private:
    struct View;
    std::unique_ptr<View> view_;
};
