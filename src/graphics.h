#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>
#include <map>
#include <string>

using Color = std::uint32_t;
using Rect = D2D1_RECT_F;
using Point = D2D1_POINT_2F;

constexpr Rect Box(float x, float y, float width, float height) {
    return {x, y, x + width, y + height};
}

enum class Font { Small, Body, Label, Section, Title, Display, Clock, Symbol, BrimTime, BrimTitle, BrimSmall, Count };

class Graphics {
public:
    bool Initialize();
    ID2D1Factory* Factory() const { return factory_.Get(); }
    IWICImagingFactory* Imaging() const;
    IDWriteTextFormat* Format(Font font) const { return fonts_[static_cast<size_t>(font)].Get(); }
    IDWriteFactory* Writer() const { return writer_.Get(); }

private:
    Microsoft::WRL::ComPtr<ID2D1Factory> factory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> writer_;
    mutable Microsoft::WRL::ComPtr<IWICImagingFactory> imaging_;
    std::array<Microsoft::WRL::ComPtr<IDWriteTextFormat>, static_cast<size_t>(Font::Count)> fonts_;
};

class Surface {
public:
    explicit Surface(const Graphics& graphics) : graphics_(graphics) {}
    bool Begin(HWND window, UINT dpi, Color background);
    bool Begin(HDC dc, const RECT& bounds, UINT dpi, Color background);
    void End();
    void Resize(HWND window, UINT dpi);
    void Reset();

    void Fill(Rect bounds, Color color, float radius = 0, float opacity = 1);
    void Outline(Rect bounds, Color color, float radius = 0, float opacity = 1);
    void Circle(Point center, float radius, Color color, float opacity = 1);
    void Ring(Point center, float radius, Color color, float opacity = 1, float stroke = 1);
    void Line(Point start, Point end, Color color, float opacity = 1);
    void Text(std::wstring_view text, Rect bounds, Font font, Color color, float opacity = 1,
              DWRITE_TEXT_ALIGNMENT alignment = DWRITE_TEXT_ALIGNMENT_LEADING);
    void Paragraph(std::wstring_view text, Rect bounds, Font font, Color color, float opacity);
    void StyledLine(std::wstring_view text, Rect box, const wchar_t* family, float size, DWRITE_FONT_WEIGHT weight,
                    DWRITE_TEXT_ALIGNMENT alignment, Color ink, Color accent, float opacity, float glow,
                    DWRITE_TEXT_RANGE highlight = {}, float letterSpacing = 0, float shadow = 0);
    float MeasureLine(std::wstring_view text, const wchar_t* family, float size, DWRITE_FONT_WEIGHT weight, float letterSpacing = 0) const;
    void SkinLine(std::wstring_view text,Rect bounds,const std::wstring& family,const std::wstring& fontFile,
                  float size,int weight,int alignment,Color color,Color digitColor,float opacity,float spacing,float digitSpacing,bool trim=false);
    void ColorGradient(Rect box, float radius, Color from, Color to, float opacity, bool diagonal, float angle = -1);
    void Gradient(Rect bounds, float radius, Color color, float opacity);
    void Triangle(Point first, Point second, Point third, Color color, float opacity);
    void Glow(Point center, float radius, Color color, float opacity);
    void Clip(Rect bounds);
    void Unclip();
    bool LocalImage(const std::wstring& path,Rect bounds,float opacity);
    void ReleaseLocalImages() { localImages_.clear(); }
    void Transform(const D2D1_MATRIX_3X2_F& matrix) { if(target_) target_->SetTransform(matrix); }

private:
    friend class LayeredSurface;
    ID2D1SolidColorBrush* Brush(Color color, float opacity);
    const Graphics& graphics_;
    HWND window_ = nullptr;
    Microsoft::WRL::ComPtr<ID2D1RenderTarget> target_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> windowTarget_;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> dcTarget_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
    std::map<std::wstring,Microsoft::WRL::ComPtr<ID2D1Bitmap>> localImages_;
    std::map<std::wstring,Microsoft::WRL::ComPtr<IDWriteFontCollection>> skinFonts_;
};

class LayeredSurface {
public:
    explicit LayeredSurface(Graphics& graphics) : graphics_(graphics), canvas_(graphics) {}
    ~LayeredSurface() { Reset(); }
    Surface* Begin(UINT width, UINT height, UINT dpi);
    bool Present(HWND window, POINT origin);
    void Reset();
    void LoadImage(const std::shared_ptr<std::vector<std::uint8_t>>& bytes);
    void Image(Rect bounds, float radius, float opacity, bool blur = false);
    bool FileIcon(const std::wstring& path, Rect bounds, float opacity);
    bool AppIcon(const std::wstring& appId, Rect bounds, float opacity);
    Color ImageAccent() const { return imageAccent_; }
    void ReleaseImage();

private:
    Graphics& graphics_;
    Surface canvas_;
    Microsoft::WRL::ComPtr<IWICBitmap> backing_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> artwork_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> blurred_;
    std::map<std::wstring, Microsoft::WRL::ComPtr<ID2D1Bitmap>> fileIcons_;
    std::shared_ptr<std::vector<std::uint8_t>> encoded_;
    Color imageAccent_ = 0;
    HDC dc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ previous_ = nullptr;
    BYTE* pixels_ = nullptr;
    UINT width_ = 0, height_ = 0, dpi_ = 0;
};

class Transition {
public:
    void Start(float milliseconds = 200);
    float Value() const;

private:
    ULONGLONG start_ = 0;
    float duration_ = 200;
};
