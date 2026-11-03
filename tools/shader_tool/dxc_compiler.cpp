#include "dxc_compiler.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wrl/client.h>

#include <dxcapi.h>

#include <algorithm>
#include <atomic>
#include <filesystem>

using Microsoft::WRL::ComPtr;

namespace shader_tool {

namespace {

std::wstring Wide(const std::string& text) {
    if (text.empty()) {
        return std::wstring();
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
    return wide;
}

// DXC's own include handler (it reads files from disk), wrapped so that every file it opens is
// written down: the dependency file of a package lists them, so changing any rebuilds it.
class RecordingIncludeHandler : public IDxcIncludeHandler {
public:
    RecordingIncludeHandler(IDxcIncludeHandler* inner, std::set<std::string>* files) : inner_(inner), files_(files) {}

    HRESULT STDMETHODCALLTYPE LoadSource(LPCWSTR filename, IDxcBlob** include_source) override {
        const HRESULT result = inner_->LoadSource(filename, include_source);
        if (SUCCEEDED(result)) {
            std::error_code error;
            const std::filesystem::path path = std::filesystem::weakly_canonical(std::filesystem::path(filename), error);
            files_->insert((error ? std::filesystem::path(filename) : path).generic_string());
        }
        return result;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (id == __uuidof(IDxcIncludeHandler) || id == __uuidof(IUnknown)) {
            *object = static_cast<IDxcIncludeHandler*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override { return --references_; }  // lives on the stack

private:
    IDxcIncludeHandler* inner_;
    std::set<std::string>* files_;
    std::atomic<ULONG> references_{1};
};

} // namespace

struct DxcCompiler::Impl {
    ComPtr<IDxcUtils> utils;
    ComPtr<IDxcCompiler3> compiler;
    ComPtr<IDxcIncludeHandler> include_handler;
};

DxcCompiler::DxcCompiler(const std::string& folder, std::string& error) : impl_(new Impl) {
    // DXC's library from `folder`, or from the program's own folder. DXC from 1.8.2505 signs what it
    // compiles itself (the validator hash is open source); only an older one needs Microsoft's
    // dxil.dll, loaded first when it is there because dxcompiler.dll looks for it by name. Compile
    // refuses DXIL that comes out unsigned.
    std::filesystem::path from = std::filesystem::path(Wide(folder));
    if (folder.empty()) {
        wchar_t program[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, program, MAX_PATH);
        from = std::filesystem::path(program).parent_path();
    }
    const std::filesystem::path dxil = from / L"dxil.dll";
    const std::filesystem::path dxcompiler = from / L"dxcompiler.dll";
    if (std::filesystem::exists(dxil)) {
        LoadLibraryExW(dxil.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    }
    HMODULE library = LoadLibraryExW(dxcompiler.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (library == nullptr) {
        error = "cannot load " + dxcompiler.string() + " (give DXC's folder with --dxc, or POLIGON_DXC_DIR in CMake)";
        return;
    }
    const auto create = reinterpret_cast<DxcCreateInstanceProc>(reinterpret_cast<void*>(GetProcAddress(library, "DxcCreateInstance")));
    if (create == nullptr || FAILED(create(CLSID_DxcUtils, IID_PPV_ARGS(&impl_->utils))) ||
        FAILED(create(CLSID_DxcCompiler, IID_PPV_ARGS(&impl_->compiler))) ||
        FAILED(impl_->utils->CreateDefaultIncludeHandler(&impl_->include_handler))) {
        impl_->compiler.Reset();
        error = "cannot start the shader compiler in " + dxcompiler.string();
    }
}

DxcCompiler::~DxcCompiler() { delete impl_; }

bool DxcCompiler::IsReady() const { return impl_->compiler != nullptr; }

CompileResult DxcCompiler::Compile(const CompileRequest& request) {
    CompileResult result;
    ComPtr<IDxcBlobEncoding> source;
    const std::wstring file = Wide(request.file);
    if (FAILED(impl_->utils->LoadFile(file.c_str(), nullptr, &source))) {
        result.messages = request.file + ": cannot read the file\n";
        return result;
    }
    result.files.insert(std::filesystem::path(request.file).lexically_normal().generic_string());

    std::vector<std::wstring> arguments = {file, L"-E", Wide(request.entry), L"-T", Wide(request.profile), L"-WX"};
    for (const std::string& directory : request.include_dirs) {
        arguments.push_back(L"-I");
        arguments.push_back(Wide(directory));
    }
    if (request.spirv) {
        arguments.push_back(L"-spirv");
    } else {
        // Shaders carry [[vk::...]] attributes that only matter for SPIR-V.
        arguments.push_back(L"-Wno-ignored-attributes");
    }
    for (const std::string& argument : request.extra_arguments) {
        arguments.push_back(Wide(argument));
    }
    std::vector<LPCWSTR> pointers;
    for (const std::wstring& argument : arguments) {
        pointers.push_back(argument.c_str());
    }

    DxcBuffer buffer{};
    buffer.Ptr = source->GetBufferPointer();
    buffer.Size = source->GetBufferSize();
    buffer.Encoding = DXC_CP_UTF8;
    RecordingIncludeHandler includes(impl_->include_handler.Get(), &result.files);
    ComPtr<IDxcResult> output;
    if (FAILED(impl_->compiler->Compile(&buffer, pointers.data(), static_cast<UINT32>(pointers.size()), &includes,
                                        IID_PPV_ARGS(&output)))) {
        result.messages = request.file + ": the compiler did not run\n";
        return result;
    }
    ComPtr<IDxcBlobUtf8> errors;
    if (SUCCEEDED(output->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errors), nullptr)) && errors != nullptr &&
        errors->GetStringLength() > 0) {
        result.messages.assign(errors->GetStringPointer(), errors->GetStringLength());
    }
    HRESULT status = E_FAIL;
    output->GetStatus(&status);
    if (FAILED(status)) {
        return result;
    }
    ComPtr<IDxcBlob> object;
    if (FAILED(output->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&object), nullptr)) || object == nullptr) {
        result.messages += request.file + ": the compiler gave no code\n";
        return result;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(object->GetBufferPointer());
    result.code.assign(bytes, bytes + object->GetBufferSize());
    // A DXIL container: "DXBC", then the 16-byte validator hash, all zero when nothing signed it,
    // and Direct3D 12 refuses such a shader outside developer mode.
    if (!request.spirv) {
        const bool signed_code = result.code.size() >= 20 &&
                                 std::any_of(result.code.begin() + 4, result.code.begin() + 20, [](std::uint8_t b) { return b != 0; });
        if (!signed_code) {
            result.messages += request.file + ": DXC gave unsigned DXIL (a DXC older than 1.8.2505 needs dxil.dll next to dxcompiler.dll)\n";
            return result;
        }
    }
    result.ok = true;
    return result;
}

} // namespace shader_tool
