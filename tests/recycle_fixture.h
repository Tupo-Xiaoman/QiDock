#pragma once
// 测试用回收站。使用真正的 IShellItem 解析选中的路径，末端只允许移动本次临时目录中的测试项。
static bool testingRecycle = false, allowRecycle = false, refuseRecycle = false;
static int prompts = 0, commits = 0;
static int batchPrompts = 0;
static bool approveBatch = false;
static wstring question;
static int WINAPI Confirm(HWND owner, LPCWSTR text, LPCWSTR caption, UINT flags) {
    if (caption && wstring(caption) == L"批量重命名") {
        VERIFY(owner && (flags & MB_DEFMASK) == MB_DEFBUTTON2 && wstring(text).find(L"分组 (2).txt") != wstring::npos);
        ++batchPrompts; return approveBatch ? IDOK : IDCANCEL;
    }
    VERIFY(testingRecycle && owner && caption && wstring(caption) == L"移到回收站");
    VERIFY((flags & MB_TYPEMASK) == MB_OKCANCEL && (flags & MB_DEFMASK) == MB_DEFBUTTON2);
    ++prompts; question = text;
    return allowRecycle ? IDOK : IDCANCEL;
}
struct TestOperation : winrt::implements<TestOperation, IFileOperation, winrt::non_agile> {
    vector<fs::path> pending;
    HRESULT STDMETHODCALLTYPE SetOwnerWindow(HWND owner) override { VERIFY(owner); return S_OK; }
    HRESULT STDMETHODCALLTYPE SetOperationFlags(DWORD flags) override {
        VERIFY((flags & FOFX_RECYCLEONDELETE) && (flags & FOF_WANTNUKEWARNING) && (flags & FOFX_ADDUNDORECORD));
        VERIFY(!(flags & FOF_NOCONFIRMATION));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DeleteItem(IShellItem* item, IFileOperationProgressSink*) override {
        PWSTR path{};
        VERIFY(item && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)));
        fs::path p(path); CoTaskMemFree(path);
        VERIFY((p.parent_path() == home || p.parent_path() == shared) && fs::exists(p));
        VERIFY(question.find(p.wstring()) != wstring::npos);
        pending.push_back(p);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PerformOperations() override {
        VERIFY(testingRecycle && allowRecycle && !pending.empty());
        if (refuseRecycle) return E_ACCESSDENIED;
        for (const auto& p : pending) {
            auto bin = root / (L"bin-" + p.filename().wstring());
            VERIFY(!fs::exists(bin));
            fs::rename(p, bin);
        }
        ++commits;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetAnyOperationsAborted(BOOL* out) override { *out = FALSE; return S_OK; }
    HRESULT STDMETHODCALLTYPE Advise(IFileOperationProgressSink*, DWORD*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Unadvise(DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetProgressMessage(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetProgressDialog(IOperationsProgressDialog*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetProperties(IPropertyChangeArray*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ApplyPropertiesToItem(IShellItem*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ApplyPropertiesToItems(IUnknown*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE RenameItem(IShellItem*, LPCWSTR, IFileOperationProgressSink*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE RenameItems(IUnknown*, LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE MoveItem(IShellItem*, IShellItem*, LPCWSTR, IFileOperationProgressSink*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE MoveItems(IUnknown*, IShellItem*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CopyItem(IShellItem*, IShellItem*, LPCWSTR, IFileOperationProgressSink*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CopyItems(IUnknown*, IShellItem*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DeleteItems(IUnknown*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE NewItem(IShellItem*, DWORD, LPCWSTR, LPCWSTR, IFileOperationProgressSink*) override { return E_NOTIMPL; }
};
static HRESULT TestCreate(REFCLSID type, IUnknown* outer, DWORD ctx, REFIID iid, void** out) {
    if (testingRecycle && type == CLSID_FileOperation) {
        auto op = winrt::make_self<TestOperation>();
        return op->QueryInterface(iid, out);
    }
    return CoCreateInstance(type, outer, ctx, iid, out);
}
