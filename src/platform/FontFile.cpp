#include "platform/FontFile.h"

namespace rm::platform {

using Microsoft::WRL::ComPtr;

FontFiles::~FontFiles() {
    if (factory_ && loader_) factory_->UnregisterFontFileLoader(loader_.Get());
}

FontFile FontFiles::Load(IDWriteFactory* dwrite, std::string_view bytes) {
    ComPtr<IDWriteFactory5> factory;
    if (bytes.empty() || !dwrite || FAILED(dwrite->QueryInterface(IID_PPV_ARGS(&factory)))) return {};
    if (!loader_) {
        ComPtr<IDWriteInMemoryFontFileLoader> loader;
        if (FAILED(factory->CreateInMemoryFontFileLoader(&loader)) || FAILED(factory->RegisterFontFileLoader(loader.Get()))) return {};
        loader_ = loader;
        factory_ = dwrite;
    }
    ComPtr<IDWriteFontFile> file;
    ComPtr<IDWriteFontSetBuilder1> builder;
    ComPtr<IDWriteFontSet> set;
    ComPtr<IDWriteFontCollection1> collection;
    ComPtr<IDWriteFontFamily> family;
    ComPtr<IDWriteLocalizedStrings> names;
    // (持ち主の指定なし: DirectWrite はバイト列の自分のコピーを持つ)
    const bool ok = SUCCEEDED(loader_->CreateInMemoryFontFileReference(factory.Get(), bytes.data(), static_cast<UINT32>(bytes.size()), nullptr, &file)) &&
                    SUCCEEDED(factory->CreateFontSetBuilder(&builder)) && SUCCEEDED(builder->AddFontFile(file.Get())) &&
                    SUCCEEDED(builder->CreateFontSet(&set)) && SUCCEEDED(factory->CreateFontCollectionFromFontSet(set.Get(), &collection)) &&
                    collection->GetFontFamilyCount() > 0 && SUCCEEDED(collection->GetFontFamily(0, &family)) &&
                    SUCCEEDED(family->GetFamilyNames(&names)) && names->GetCount() > 0;
    if (!ok) return {};
    UINT32 len = 0;
    names->GetStringLength(0, &len);
    std::wstring name(len + 1, L'\0');
    names->GetString(0, name.data(), len + 1);
    name.resize(len);
    return {collection, name};
}

}  // namespace rm::platform
