#include "graphics.h"
#include <dwrite_3.h>
#include <cwctype>
#include <filesystem>

#include <algorithm>
#include <cmath>
#include <dwrite_1.h>
#include <shellapi.h>
#include <shlobj.h>

using Microsoft::WRL::ComPtr;

namespace {
// The Win32 font picker uses the legacy face name for this typeface.
HRESULT CreateLyricFormat(IDWriteFactory* writer, const wchar_t* family, float size, DWRITE_FONT_WEIGHT weight,
                         IDWriteTextFormat** format) {
    const bool rage = _wcsicmp(family, L"Rage Italic") == 0;
    return writer->CreateTextFormat(rage ? L"Rage" : family, nullptr, weight,
                                   rage ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                                   DWRITE_FONT_STRETCH_NORMAL, size, L"", format);
}

void SetLyricSpacing(IDWriteTextLayout* layout, float spacing, size_t characters) {
    if (spacing == 0) return;
    ComPtr<IDWriteTextLayout1> adjust;
    if (SUCCEEDED(layout->QueryInterface(IID_PPV_ARGS(adjust.GetAddressOf())))) {
        adjust->SetCharacterSpacing(0, spacing, 0, {0, static_cast<UINT32>(characters)});
    }
}
}

bool Graphics::Initialize() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory_.GetAddressOf())) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(writer_.GetAddressOf())))) return false;

    struct FontSpec { float size; DWRITE_FONT_WEIGHT weight; const wchar_t* face; };
    constexpr FontSpec specs[] = {
        {12, DWRITE_FONT_WEIGHT_NORMAL, L"Segoe UI"},
        {14, DWRITE_FONT_WEIGHT_NORMAL, L"Segoe UI"},
        {14, DWRITE_FONT_WEIGHT_SEMI_BOLD, L"Segoe UI"},
        {21, DWRITE_FONT_WEIGHT_SEMI_BOLD, L"Segoe UI"},
        {33, DWRITE_FONT_WEIGHT_SEMI_BOLD, L"Segoe UI"},
        {43, DWRITE_FONT_WEIGHT_SEMI_BOLD, L"Segoe UI"},
        {42, DWRITE_FONT_WEIGHT_LIGHT, L"Segoe UI"},
        {16, DWRITE_FONT_WEIGHT_NORMAL, L"Segoe Fluent Icons"},
        {10.7f, DWRITE_FONT_WEIGHT_NORMAL, L"Segoe UI Variable Text"},
        {16, DWRITE_FONT_WEIGHT_BOLD, L"Segoe UI Variable Text"},
        {13.3f, DWRITE_FONT_WEIGHT_SEMI_BOLD, L"Segoe UI Variable Text"},
    };
    static_assert(std::size(specs) == static_cast<size_t>(Font::Count));
    for (size_t index = 0; index < fonts_.size(); ++index) {
        const auto& spec = specs[index];
        if (FAILED(writer_->CreateTextFormat(spec.face, nullptr, spec.weight, DWRITE_FONT_STYLE_NORMAL,
                                            DWRITE_FONT_STRETCH_NORMAL, spec.size, L"",
                                            fonts_[index].GetAddressOf()))) return false;
        fonts_[index]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        fonts_[index]->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        ComPtr<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(writer_->CreateEllipsisTrimmingSign(fonts_[index].Get(), ellipsis.GetAddressOf()))) {
            const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            fonts_[index]->SetTrimming(&trimming, ellipsis.Get());
        }
    }
    return true;
}

IWICImagingFactory* Graphics::Imaging() const {
    if (!imaging_) CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(imaging_.GetAddressOf()));
    return imaging_.Get();
}

bool Surface::Begin(HWND window, UINT dpi, Color background) {
    if (!target_) {
        RECT client{};
        GetClientRect(window, &client);
        if (client.right <= 0 || client.bottom <= 0) return false;
        const float scale = static_cast<float>(dpi);
        const auto pixels = D2D1::SizeU(static_cast<UINT32>(client.right), static_cast<UINT32>(client.bottom));
        if (FAILED(graphics_.Factory()->CreateHwndRenderTarget(
                D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), scale, scale),
                D2D1::HwndRenderTargetProperties(window, pixels), windowTarget_.GetAddressOf())) ||
            FAILED(windowTarget_->CreateSolidColorBrush(D2D1::ColorF(background), brush_.GetAddressOf()))) {
            Reset();
            return false;
        }
        target_ = windowTarget_;
    }
    window_ = window;
    target_->BeginDraw();
    target_->Clear(D2D1::ColorF(background));
    return true;
}

bool Surface::Begin(HDC dc, const RECT& bounds, UINT dpi, Color background) {
    if (!dcTarget_) {
        const auto format = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE);
        const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, format);
        if (FAILED(graphics_.Factory()->CreateDCRenderTarget(&properties,
                                                            dcTarget_.GetAddressOf())) ||
            FAILED(dcTarget_->CreateSolidColorBrush(D2D1::ColorF(background), brush_.GetAddressOf()))) {
            Reset();
            return false;
        }
        target_ = dcTarget_;
    }
    if (FAILED(dcTarget_->BindDC(dc, &bounds))) return false;
    dcTarget_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
    target_->BeginDraw();
    target_->Clear(D2D1::ColorF(background));
    return true;
}

void Surface::End() {
    const HRESULT result = target_->EndDraw();
    if (result == D2DERR_RECREATE_TARGET && window_) InvalidateRect(window_, nullptr, FALSE);
    if (FAILED(result)) Reset();
}

void Surface::Resize(HWND window, UINT dpi) {
    if (!windowTarget_) return;
    RECT client{};
    GetClientRect(window, &client);
    if (client.right > 0 && client.bottom > 0) {
        target_->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
        if (FAILED(windowTarget_->Resize(D2D1::SizeU(static_cast<UINT32>(client.right),
                                              static_cast<UINT32>(client.bottom))))) Reset();
    }
}

void Surface::Reset() {
    ReleaseLocalImages();
    skinFonts_.clear();
    brush_.Reset();
    target_.Reset();
    windowTarget_.Reset();
    dcTarget_.Reset();
    window_ = nullptr;
}

void Surface::SkinLine(std::wstring_view text,Rect bounds,const std::wstring& family,const std::wstring& fontFile,
                       float size,int weight,int alignment,Color color,Color digitColor,float opacity,float spacing,float digitSpacing,bool trim) {
    if(text.empty() || opacity<=0 || bounds.right<=bounds.left || bounds.bottom<=bounds.top) return;
    auto* writer=graphics_.Writer();
    IDWriteFontCollection* collection=nullptr;
    if(!fontFile.empty()) {
        auto found=skinFonts_.find(fontFile);
        if(found==skinFonts_.end()) {
            if(skinFonts_.size()>=12) skinFonts_.clear();
            auto& cached=skinFonts_[fontFile];
            auto extension=std::filesystem::path(fontFile).extension().wstring();
            CharLowerBuffW(extension.data(),static_cast<DWORD>(extension.size()));
            std::error_code error;
            const auto length=std::filesystem::file_size(fontFile,error);
            if(!error && length>0 && length<=4*1024*1024 && (extension==L".ttf" || extension==L".otf")) {
                ComPtr<IDWriteFactory5> factory;
                ComPtr<IDWriteFontFile> file;
                ComPtr<IDWriteFontSetBuilder1> builder;
                ComPtr<IDWriteFontSet> set;
                ComPtr<IDWriteFontCollection1> fonts;
                if(SUCCEEDED(writer->QueryInterface(IID_PPV_ARGS(factory.GetAddressOf()))) &&
                   SUCCEEDED(factory->CreateFontFileReference(fontFile.c_str(),nullptr,file.GetAddressOf())) &&
                   SUCCEEDED(factory->CreateFontSetBuilder(builder.GetAddressOf())) && SUCCEEDED(builder->AddFontFile(file.Get())) &&
                   SUCCEEDED(builder->CreateFontSet(set.GetAddressOf())) &&
                   SUCCEEDED(factory->CreateFontCollectionFromFontSet(set.Get(),fonts.GetAddressOf()))) cached=std::move(fonts);
            }
            found=skinFonts_.find(fontFile);
        }
        collection=found->second.Get();
    }
    ComPtr<IDWriteTextFormat> format;
    const auto fontWeight=static_cast<DWRITE_FONT_WEIGHT>(weight);
    const wchar_t* renderFamily=family.c_str();
    wchar_t collectionName[256]{};
    if(collection) {
        UINT32 index=0;
        BOOL available=FALSE;
        if(SUCCEEDED(collection->FindFamilyName(renderFamily,&index,&available)) && !available) {
            ComPtr<IDWriteFontFamily> first;
            ComPtr<IDWriteLocalizedStrings> names;
            if(SUCCEEDED(collection->GetFontFamily(0,first.GetAddressOf())) &&
               SUCCEEDED(first->GetFamilyNames(names.GetAddressOf())) &&
               SUCCEEDED(names->GetString(0,collectionName,ARRAYSIZE(collectionName)))) renderFamily=collectionName;
        }
    }
    if(FAILED(writer->CreateTextFormat(renderFamily,collection,fontWeight,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,
                                       size,L"",format.GetAddressOf()))) return;
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    format->SetTextAlignment(alignment==1?DWRITE_TEXT_ALIGNMENT_CENTER:alignment==2?DWRITE_TEXT_ALIGNMENT_TRAILING:DWRITE_TEXT_ALIGNMENT_LEADING);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    ComPtr<IDWriteInlineObject> ellipsis;
    if(trim && SUCCEEDED(writer->CreateEllipsisTrimmingSign(format.Get(),ellipsis.GetAddressOf()))) {
        const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
        format->SetTrimming(&trimming,ellipsis.Get());
    }
    ComPtr<IDWriteTextLayout> layout;
    if(FAILED(writer->CreateTextLayout(text.data(),static_cast<UINT32>(text.size()),format.Get(),bounds.right-bounds.left,
                                       bounds.bottom-bounds.top,layout.GetAddressOf()))) return;
    SetLyricSpacing(layout.Get(),spacing,text.size());
    ComPtr<IDWriteTextLayout1> detailed;
    if(digitSpacing) layout.As(&detailed);
    ComPtr<ID2D1SolidColorBrush> digits;
    if(digitColor<=0xffffff) target_->CreateSolidColorBrush(D2D1::ColorF(digitColor,opacity),digits.GetAddressOf());
    for(UINT index=0;index<text.size();++index) if(std::iswdigit(text[index])) {
        const DWRITE_TEXT_RANGE range{index,1};
        if(digits) layout->SetDrawingEffect(digits.Get(),range);
        if(detailed) detailed->SetCharacterSpacing(digitSpacing/2,digitSpacing/2,digitSpacing<0?size*.45f:0,range);
    }
    target_->DrawTextLayout({bounds.left,bounds.top},layout.Get(),Brush(color,opacity),D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

bool Surface::LocalImage(const std::wstring& path,Rect bounds,float opacity) {
    if(path.empty() || !target_) return false;
    auto found=localImages_.find(path);
    if(found==localImages_.end()) {
        if(localImages_.size()>=16) localImages_.clear();
        auto& image=localImages_[path];
        std::error_code error;
        const auto size=std::filesystem::file_size(path,error);
        auto* imaging=graphics_.Imaging();
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICBitmapScaler> scaler;
        ComPtr<IWICFormatConverter> converter;
        UINT width=0,height=0;
        if(!error && size>0 && size<=4*1024*1024 && imaging &&
           SUCCEEDED(imaging->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,decoder.GetAddressOf())) &&
           SUCCEEDED(decoder->GetFrame(0,frame.GetAddressOf())) && SUCCEEDED(frame->GetSize(&width,&height)) &&
           width && height && width<=2048 && height<=2048 && SUCCEEDED(imaging->CreateBitmapScaler(scaler.GetAddressOf()))) {
            const auto maximum=std::max({width,height,384u});
            if(SUCCEEDED(scaler->Initialize(frame.Get(),std::max(1u,width*384/maximum),std::max(1u,height*384/maximum),WICBitmapInterpolationModeFant)) &&
               SUCCEEDED(imaging->CreateFormatConverter(converter.GetAddressOf())) &&
               SUCCEEDED(converter->Initialize(scaler.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)))
                target_->CreateBitmapFromWicBitmap(converter.Get(),image.GetAddressOf());
        }
        found=localImages_.find(path);
    }
    const auto& image=found->second;
    if(!image) return false;
    const auto size=image->GetSize();
    const auto scale=std::min((bounds.right-bounds.left)/size.width,(bounds.bottom-bounds.top)/size.height);
    const auto width=size.width*scale,height=size.height*scale;
    const auto rect=Box((bounds.left+bounds.right-width)/2,(bounds.top+bounds.bottom-height)/2,width,height);
    target_->DrawBitmap(image.Get(),rect,opacity,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    return true;
}

ID2D1SolidColorBrush* Surface::Brush(Color color, float opacity) {
    brush_->SetColor(D2D1::ColorF(color, opacity));
    return brush_.Get();
}

void Surface::Fill(Rect bounds, Color color, float radius, float opacity) {
    if (radius > 0) target_->FillRoundedRectangle(D2D1::RoundedRect(bounds, radius, radius), Brush(color, opacity));
    else target_->FillRectangle(bounds, Brush(color, opacity));
}

void Surface::Outline(Rect bounds, Color color, float radius, float opacity) {
    if (radius > 0) target_->DrawRoundedRectangle(D2D1::RoundedRect(bounds, radius, radius), Brush(color, opacity));
    else target_->DrawRectangle(bounds, Brush(color, opacity));
}

void Surface::Circle(Point center, float radius, Color color, float opacity) {
    target_->FillEllipse(D2D1::Ellipse(center, radius, radius), Brush(color, opacity));
}

void Surface::Ring(Point center, float radius, Color color, float opacity, float stroke) {
    target_->DrawEllipse(D2D1::Ellipse(center, radius, radius), Brush(color, opacity), stroke);
}

void Surface::Line(Point start, Point end, Color color, float opacity) {
    target_->DrawLine(start, end, Brush(color, opacity));
}

void Surface::Text(std::wstring_view text, Rect bounds, Font font, Color color, float opacity,
                   DWRITE_TEXT_ALIGNMENT alignment) {
    auto* format = graphics_.Format(font);
    format->SetTextAlignment(alignment);
    target_->DrawText(text.data(), static_cast<UINT32>(text.size()), format, bounds,
                      Brush(color, opacity), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void Surface::Paragraph(std::wstring_view text, Rect bounds, Font font, Color color, float opacity) {
    auto* format = graphics_.Format(font);
    format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    target_->DrawText(text.data(), static_cast<UINT32>(text.size()), format, bounds,
                      Brush(color, opacity), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void Surface::StyledLine(std::wstring_view text, Rect box, const wchar_t* family, float size, DWRITE_FONT_WEIGHT weight,
                         DWRITE_TEXT_ALIGNMENT alignment, Color ink, Color accent, float opacity, float glow,
                         DWRITE_TEXT_RANGE highlight, float letterSpacing, float shadow) {
    if (text.empty() || opacity <= 0) return;
    auto* writer = graphics_.Writer();
    ComPtr<IDWriteTextFormat> format;
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(CreateLyricFormat(writer, family, size, weight, format.GetAddressOf()))) return;
    format->SetTextAlignment(alignment);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    ComPtr<IDWriteInlineObject> ellipsis;
    if (SUCCEEDED(writer->CreateEllipsisTrimmingSign(format.Get(), ellipsis.GetAddressOf()))) {
        const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        format->SetTrimming(&trimming, ellipsis.Get());
    }
    if (FAILED(writer->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), format.Get(), box.right - box.left,
                                        box.bottom - box.top, layout.GetAddressOf()))) return;
    SetLyricSpacing(layout.Get(), letterSpacing, text.size());
    const auto origin = D2D1::Point2F(box.left, box.top);
    constexpr auto clip = D2D1_DRAW_TEXT_OPTIONS_CLIP;
    target_->DrawTextLayout({origin.x, origin.y + 1.5f}, layout.Get(), Brush(0x08090c, opacity * 0.86f), clip);
    if (shadow > 0) target_->DrawTextLayout({origin.x + 2.5f, origin.y + 4}, layout.Get(), Brush(0, opacity * shadow), clip);
    if (glow > 0) {
        const float reach = 1 + 3 * glow;
        const Point offsets[]{{reach, 0}, {-reach, 0}, {0, reach}, {0, -reach}};
        auto* halo = Brush(accent, 0.12f * glow * opacity);
        for (const auto offset : offsets) target_->DrawTextLayout({origin.x + offset.x, origin.y + offset.y}, layout.Get(), halo, clip);
    }
    ComPtr<ID2D1SolidColorBrush> highlighted;
    if (highlight.length && SUCCEEDED(target_->CreateSolidColorBrush(D2D1::ColorF(accent, opacity), highlighted.GetAddressOf()))) {
        layout->SetDrawingEffect(highlighted.Get(), highlight);
    }
    target_->DrawTextLayout(origin, layout.Get(), Brush(ink, opacity), clip);
}

float Surface::MeasureLine(std::wstring_view text, const wchar_t* family, float size, DWRITE_FONT_WEIGHT weight, float letterSpacing) const {
    ComPtr<IDWriteTextFormat> format;
    ComPtr<IDWriteTextLayout> layout;
    auto* writer = graphics_.Writer();
    if (FAILED(CreateLyricFormat(writer, family, size, weight, format.GetAddressOf())) ||
        FAILED(writer->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), format.Get(), 32768, size * 2,
                                        layout.GetAddressOf()))) return static_cast<float>(text.size()) * size * 0.5f;
    SetLyricSpacing(layout.Get(), letterSpacing, text.size());
    DWRITE_TEXT_METRICS metrics{};
    return SUCCEEDED(layout->GetMetrics(&metrics)) ? metrics.widthIncludingTrailingWhitespace : 0;
}

void Surface::ColorGradient(Rect box, float radius, Color from, Color to, float opacity, bool diagonal, float angle) {
    const D2D1_GRADIENT_STOP stops[]{{0.0f, D2D1::ColorF(from, opacity)}, {1.0f, D2D1::ColorF(to, opacity)}};
    ComPtr<ID2D1GradientStopCollection> colors;
    ComPtr<ID2D1LinearGradientBrush> brush;
    Point start{box.left, box.top}, end{diagonal ? box.right : box.left, box.bottom};
    if (angle >= 0) {
        const float radians = angle * 0.0174532925f;
        const float x = std::cos(radians), y = -std::sin(radians);
        const float reach = (std::abs(x) * (box.right - box.left) + std::abs(y) * (box.bottom - box.top)) / 2;
        const Point center{(box.left + box.right) / 2, (box.top + box.bottom) / 2};
        start = {center.x - x * reach, center.y - y * reach};
        end = {center.x + x * reach, center.y + y * reach};
    }
    if (SUCCEEDED(target_->CreateGradientStopCollection(stops, ARRAYSIZE(stops), colors.GetAddressOf())) &&
        SUCCEEDED(target_->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(start, end), colors.Get(), brush.GetAddressOf()))) {
        target_->FillRoundedRectangle(D2D1::RoundedRect(box, radius, radius), brush.Get());
    }
}

void Surface::Gradient(Rect bounds, float radius, Color color, float opacity) {
    const D2D1_GRADIENT_STOP stops[]{{0, D2D1::ColorF(color, opacity)}, {0.75f, D2D1::ColorF(color, 0)},
                                     {1, D2D1::ColorF(color, 0)}};
    ComPtr<ID2D1GradientStopCollection> collection;
    ComPtr<ID2D1LinearGradientBrush> brush;
    if (SUCCEEDED(target_->CreateGradientStopCollection(stops, ARRAYSIZE(stops), collection.GetAddressOf())) &&
        SUCCEEDED(target_->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(
            {bounds.left, bounds.top}, {bounds.right, bounds.top}), collection.Get(), brush.GetAddressOf()))) {
        target_->FillRoundedRectangle(D2D1::RoundedRect(bounds, radius, radius), brush.Get());
    }
}

void Surface::Triangle(Point first, Point second, Point third, Color color, float opacity) {
    ComPtr<ID2D1PathGeometry> path;
    ComPtr<ID2D1GeometrySink> sink;
    if (SUCCEEDED(graphics_.Factory()->CreatePathGeometry(path.GetAddressOf())) && SUCCEEDED(path->Open(sink.GetAddressOf()))) {
        sink->BeginFigure(first, D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(second);
        sink->AddLine(third);
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (SUCCEEDED(sink->Close())) target_->FillGeometry(path.Get(), Brush(color, opacity));
    }
}

void Surface::Glow(Point center, float radius, Color color, float opacity) {
    const D2D1_GRADIENT_STOP stops[] = {
        {0, D2D1::ColorF(color, opacity)}, {0.53f, D2D1::ColorF(color, opacity * 0.36f)},
        {1, D2D1::ColorF(color, 0)},
    };
    ComPtr<ID2D1GradientStopCollection> gradient;
    ComPtr<ID2D1RadialGradientBrush> glow;
    if (SUCCEEDED(target_->CreateGradientStopCollection(stops, ARRAYSIZE(stops), gradient.GetAddressOf())) &&
        SUCCEEDED(target_->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(center,
            D2D1::Point2F(), radius, radius), gradient.Get(), glow.GetAddressOf()))) {
        target_->FillEllipse(D2D1::Ellipse(center, radius, radius), glow.Get());
    }
}

void Surface::Clip(Rect bounds) { target_->PushAxisAlignedClip(bounds, D2D1_ANTIALIAS_MODE_ALIASED); }

void Surface::Unclip() { target_->PopAxisAlignedClip(); }

void Transition::Start(float milliseconds) {
    duration_ = std::max(milliseconds, 1.0f);
    start_ = GetTickCount64();
}

float Transition::Value() const {
    if (!start_) return 1;
    const float elapsed = static_cast<float>(GetTickCount64() - start_);
    const float remainder = 1 - std::min(elapsed / duration_, 1.0f);
    return 1 - remainder * remainder * remainder;
}

Surface* LayeredSurface::Begin(UINT width, UINT height, UINT dpi) {
    if (width != width_ || height != height_ || dpi != dpi_) Reset();
    if (!canvas_.target_) {
        auto* imaging = graphics_.Imaging();
        if (!imaging || FAILED(imaging->CreateBitmap(width, height, GUID_WICPixelFormat32bppPBGRA,
                                                       WICBitmapCacheOnLoad, backing_.GetAddressOf()))) return nullptr;
        const auto format = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
        const float density = static_cast<float>(dpi);
        if (FAILED(graphics_.Factory()->CreateWicBitmapRenderTarget(backing_.Get(),
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, format, density, density),
            canvas_.target_.GetAddressOf())) ||
            FAILED(canvas_.target_->CreateSolidColorBrush(D2D1::ColorF(0), canvas_.brush_.GetAddressOf()))) {
            Reset();
            return nullptr;
        }
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = static_cast<LONG>(width);
        info.bmiHeader.biHeight = -static_cast<LONG>(height);
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        dc_ = CreateCompatibleDC(nullptr);
        void* pixels = nullptr;
        if (dc_) dib_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!dib_) { Reset(); return nullptr; }
        previous_ = SelectObject(dc_, dib_);
        if (!previous_ || previous_ == HGDI_ERROR) { previous_ = nullptr; Reset(); return nullptr; }
        pixels_ = static_cast<BYTE*>(pixels);
        width_ = width;
        height_ = height;
        dpi_ = dpi;
        canvas_.target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    }
    canvas_.target_->BeginDraw();
    canvas_.target_->Clear(D2D1::ColorF(0u, 0.0f));
    return &canvas_;
}

bool LayeredSurface::Present(HWND window, POINT origin) {
    if (FAILED(canvas_.target_->EndDraw()) || FAILED(backing_->CopyPixels(nullptr, width_ * 4,
                                                                        width_ * height_ * 4, pixels_))) {
        Reset();
        return false;
    }
    SIZE size{static_cast<LONG>(width_), static_cast<LONG>(height_)};
    POINT zero{};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    return UpdateLayeredWindow(window, nullptr, &origin, &size, dc_, &zero, 0, &blend, ULW_ALPHA) != FALSE;
}

void LayeredSurface::ReleaseImage() {
    artwork_.Reset();
    blurred_.Reset();
    encoded_.reset();
    imageAccent_ = 0;
}

void LayeredSurface::Reset() {
    ReleaseImage();
    fileIcons_.clear();
    canvas_.Reset();
    backing_.Reset();
    if (previous_) SelectObject(dc_, previous_);
    if (dib_) DeleteObject(dib_);
    if (dc_) DeleteDC(dc_);
    dc_ = nullptr;
    dib_ = nullptr;
    previous_ = nullptr;
    pixels_ = nullptr;
    width_ = height_ = dpi_ = 0;
}

bool LayeredSurface::FileIcon(const std::wstring& path, Rect bounds, float opacity) {
    if (fileIcons_.size() >= 25) fileIcons_.clear();
    auto [entry, added] = fileIcons_.try_emplace(path);
    if (added) {
        auto* imaging = graphics_.Imaging();
        SHFILEINFOW info{};
        ComPtr<IWICBitmap> icon;
        ComPtr<IWICFormatConverter> pixels;
        if (imaging && SHGetFileInfoW(path.c_str(), 0, &info, sizeof(info), SHGFI_ICON | SHGFI_LARGEICON) && info.hIcon &&
            SUCCEEDED(imaging->CreateBitmapFromHICON(info.hIcon, icon.GetAddressOf())) &&
            SUCCEEDED(imaging->CreateFormatConverter(pixels.GetAddressOf())) &&
            SUCCEEDED(pixels->Initialize(icon.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                         nullptr, 0, WICBitmapPaletteTypeCustom))) {
            canvas_.target_->CreateBitmapFromWicBitmap(pixels.Get(), entry->second.GetAddressOf());
        }
        if (info.hIcon) DestroyIcon(info.hIcon);
    }
    if (!entry->second) return false;
    canvas_.target_->DrawBitmap(entry->second.Get(), bounds, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    return true;
}

bool LayeredSurface::AppIcon(const std::wstring& appId, Rect bounds, float opacity) {
    if (appId.empty()) return false;
    if (fileIcons_.size() >= 25) fileIcons_.clear();
    auto [entry, added] = fileIcons_.try_emplace(L"app:" + appId);
    if (added) {
        ComPtr<IShellItemImageFactory> item;
        HBITMAP bitmap = nullptr;
        auto* imaging = graphics_.Imaging();
        if (imaging && SUCCEEDED(SHCreateItemInKnownFolder(FOLDERID_AppsFolder, 0, appId.c_str(),
                                                          IID_PPV_ARGS(item.GetAddressOf()))) &&
            SUCCEEDED(item->GetImage({40, 40}, SIIGBF_ICONONLY, &bitmap))) {
            ComPtr<IWICBitmap> icon;
            ComPtr<IWICFormatConverter> pixels;
            if (SUCCEEDED(imaging->CreateBitmapFromHBITMAP(bitmap, nullptr, WICBitmapUsePremultipliedAlpha, icon.GetAddressOf())) &&
                SUCCEEDED(imaging->CreateFormatConverter(pixels.GetAddressOf())) &&
                SUCCEEDED(pixels->Initialize(icon.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                             nullptr, 0, WICBitmapPaletteTypeCustom))) {
                canvas_.target_->CreateBitmapFromWicBitmap(pixels.Get(), entry->second.GetAddressOf());
            }
            DeleteObject(bitmap);
        }
    }
    if (!entry->second) return false;
    canvas_.target_->DrawBitmap(entry->second.Get(), bounds, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    return true;
}

void LayeredSurface::LoadImage(const std::shared_ptr<std::vector<std::uint8_t>>& bytes) {
    if (encoded_ != bytes) {
        ReleaseImage();
        encoded_ = bytes;
        auto* imaging = graphics_.Imaging();
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICBitmapScaler> scale;
        ComPtr<IWICFormatConverter> pixels;
        UINT width = 0, height = 0;
        if (bytes && !bytes->empty() && imaging && SUCCEEDED(imaging->CreateStream(stream.GetAddressOf())) &&
            SUCCEEDED(stream->InitializeFromMemory(bytes->data(), static_cast<DWORD>(bytes->size()))) &&
            SUCCEEDED(imaging->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf())) &&
            SUCCEEDED(decoder->GetFrame(0, frame.GetAddressOf())) && SUCCEEDED(frame->GetSize(&width, &height)) &&
            width && height && width <= 4096 && height <= 4096 && SUCCEEDED(imaging->CreateBitmapScaler(scale.GetAddressOf())) &&
            SUCCEEDED(scale->Initialize(frame.Get(), 112, 112, WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(imaging->CreateFormatConverter(pixels.GetAddressOf())) &&
            SUCCEEDED(pixels->Initialize(scale.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                         nullptr, 0, WICBitmapPaletteTypeCustom))) {
            canvas_.target_->CreateBitmapFromWicBitmap(pixels.Get(), artwork_.GetAddressOf());
            ComPtr<IWICBitmapScaler> blur;
            if (SUCCEEDED(imaging->CreateBitmapScaler(blur.GetAddressOf())) &&
                SUCCEEDED(blur->Initialize(pixels.Get(), 6, 6, WICBitmapInterpolationModeFant))) {
                canvas_.target_->CreateBitmapFromWicBitmap(blur.Get(), blurred_.GetAddressOf());
            }
            constexpr UINT size = 112;
            std::vector<BYTE> raw(size * size * 4);
            if (SUCCEEDED(pixels->CopyPixels(nullptr, size * 4, static_cast<UINT>(raw.size()), raw.data()))) {
                double red = 0, green = 0, blue = 0, weight = 0;
                for (size_t index = 0; index < raw.size(); index += 28) {
                    const auto b = raw[index], g = raw[index + 1], r = raw[index + 2];
                    const int high = std::max({r, g, b}), low = std::min({r, g, b});
                    if (raw[index + 3] < 220 || high < 32 || high - low < 18) continue;
                    const double importance = static_cast<double>(high - low) * high;
                    red += importance * r;
                    green += importance * g;
                    blue += importance * b;
                    weight += importance;
                }
                if (weight > 0) {
                    const double factor = 230 / std::max({red, green, blue});
                    imageAccent_ = (static_cast<Color>(red * factor) << 16) |
                                   (static_cast<Color>(green * factor) << 8) | static_cast<Color>(blue * factor);
                }
            }
        }
    }
}

void LayeredSurface::Image(Rect bounds, float radius, float opacity, bool blur) {
    auto* image = blur ? blurred_.Get() : artwork_.Get();
    if (!image) return;
    ComPtr<ID2D1RoundedRectangleGeometry> mask;
    if (FAILED(graphics_.Factory()->CreateRoundedRectangleGeometry(D2D1::RoundedRect(bounds, radius, radius),
                                                                    mask.GetAddressOf()))) return;
    canvas_.target_->PushLayer(D2D1::LayerParameters(bounds, mask.Get()), nullptr);
    canvas_.target_->DrawBitmap(image, bounds, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    canvas_.target_->PopLayer();
}
