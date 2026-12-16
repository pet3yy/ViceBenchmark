#include "png_card.h"

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")

namespace vb {

namespace {

using namespace Gdiplus;

static std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

static Color fpsColor(double fps) {
    if (fps >= 60.0) return Color(255, 62, 230, 139);
    if (fps >= 45.0) return Color(255, 44, 230, 255);
    if (fps >= 30.0) return Color(255, 255, 209, 71);
    return Color(255, 255, 77, 94);
}

static Color gradeColor(char g) {
    if (g == 'S' || g == 'A') return Color(255, 62, 230, 139);
    if (g == 'B')             return Color(255, 44, 230, 255);
    if (g == 'C')             return Color(255, 255, 209, 71);
    return Color(255, 255, 77, 94);
}

static void fillRoundRect(Graphics& g, float x, float y, float w, float h, float r, const Brush& br) {
    GraphicsPath path;
    float d = r * 2.0f;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
    g.FillPath(&br, &path);
}

static void strokeRoundRect(Graphics& g, float x, float y, float w, float h, float r, const Pen& pen) {
    GraphicsPath path;
    float d = r * 2.0f;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
    g.DrawPath(&pen, &path);
}

static bool getPngEncoderClsid(CLSID* outClsid) {
    UINT num = 0, size = 0;
    GetImageEncodersSize(&num, &size);
    if (size == 0) return false;
    std::vector<BYTE> buf(size);
    auto* encoders = reinterpret_cast<ImageCodecInfo*>(buf.data());
    GetImageEncoders(num, size, encoders);
    for (UINT i = 0; i < num; ++i) {
        if (wcscmp(encoders[i].MimeType, L"image/png") == 0) {
            *outClsid = encoders[i].Clsid;
            return true;
        }
    }
    return false;
}

} // namespace

bool saveReportPng(const BenchmarkReport& report,
                   const std::vector<FrameSample>& samples,
                   const std::string& pngPath) {
    GdiplusStartupInput gsi;
    ULONG_PTR token = 0;
    if (GdiplusStartup(&token, &gsi, nullptr) != Ok) {
        return false;
    }

    bool savedOk = false;
    {
        const int W = 1200;
        const int sceneRows = static_cast<int>(report.scenes.size());
        const int H = 560 + (std::max)(1, sceneRows) * 38;

        Bitmap bmp(W, H, PixelFormat32bppARGB);
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);

        // Background gradient
        LinearGradientBrush bgBrush(Point(0, 0), Point(W, H),
                                    Color(255, 16, 13, 30), Color(255, 9, 12, 20));
        g.FillRectangle(&bgBrush, 0, 0, W, H);

        // Top Vice City 3-stop neon accent bar
        LinearGradientBrush topBar(Point(0, 0), Point(W, 0),
                                   Color(255, 255, 46, 136), Color(255, 44, 230, 255));
        Color blendColors[3] = {Color(255, 255, 46, 136), Color(255, 162, 75, 255), Color(255, 44, 230, 255)};
        REAL  blendPos[3]    = {0.0f, 0.45f, 1.0f};
        topBar.SetInterpolationColors(blendColors, blendPos, 3);
        g.FillRectangle(&topBar, 0, 0, W, 6);

        // Fonts & Brushes
        FontFamily ff(L"Segoe UI");
        Font fTitle(&ff, 26, FontStyleBold, UnitPixel);
        Font fSub(&ff, 13, FontStyleRegular, UnitPixel);
        Font fLabel(&ff, 11, FontStyleBold, UnitPixel);
        Font fKpi(&ff, 34, FontStyleBold, UnitPixel);
        Font fSmall(&ff, 12, FontStyleRegular, UnitPixel);
        Font fTable(&ff, 13, FontStyleRegular, UnitPixel);
        Font fTableBold(&ff, 13, FontStyleBold, UnitPixel);
        Font fEmblem(&ff, 18, FontStyleBold, UnitPixel);

        SolidBrush brWhite(Color(255, 245, 248, 255));
        SolidBrush brSoft(Color(255, 203, 213, 232));
        SolidBrush brMuted(Color(255, 141, 156, 181));
        SolidBrush brCyan(Color(255, 44, 230, 255));
        SolidBrush brPink(Color(255, 255, 46, 136));
        SolidBrush brCard(Color(235, 19, 25, 38));
        SolidBrush brWell(Color(245, 8, 11, 18));
        Pen        penBorder(Color(255, 38, 50, 74), 1.0f);

        StringFormat fmtLeft, fmtCenter, fmtRight;
        fmtLeft.SetAlignment(StringAlignmentNear);
        fmtCenter.SetAlignment(StringAlignmentCenter);
        fmtRight.SetAlignment(StringAlignmentFar);

        // Brand Emblem (VB Sunset Box)
        const float ex = 32.0f, ey = 24.0f, es = 52.0f;
        SolidBrush brEmbBg(Color(255, 22, 27, 46));
        fillRoundRect(g, ex, ey, es, es, 8.0f, brEmbBg);
        Color bands[5] = {
            Color(235, 255, 209, 71),
            Color(235, 255, 122, 69),
            Color(235, 255, 46, 136),
            Color(235, 162, 75, 255),
            Color(235, 44, 230, 255)
        };
        for (int i = 0; i < 5; ++i) {
            SolidBrush b(bands[i]);
            g.FillRectangle(&b, ex + 7.0f, ey + 7.0f + i * 7.8f, es - 14.0f, 5.5f);
        }
        SolidBrush brDarkText(Color(255, 11, 14, 23));
        g.DrawString(L"VB", -1, &fEmblem, RectF(ex, ey + 13.0f, es, 28.0f), &fmtCenter, &brDarkText);
        strokeRoundRect(g, ex, ey, es, es, 8.0f, Pen(Color(180, 44, 230, 255), 1.2f));

        // Title + System specs
        g.DrawString(L"VICE BENCHMARK", -1, &fTitle, PointF(98.0f, 20.0f), &brWhite);

        char sys1[256], sys2[256];
        std::snprintf(sys1, sizeof(sys1), "GPU: %s  |  CPU: %s (%dT)  |  RAM: %llu GB  |  Res: %dx%d",
                      report.adapter.gpuName.empty() ? "Unknown GPU" : report.adapter.gpuName.c_str(),
                      report.cpuName.empty() ? "Unknown CPU" : report.cpuName.c_str(),
                      report.cpuThreads, static_cast<unsigned long long>(report.ramGB),
                      report.adapter.width, report.adapter.height);
        std::snprintf(sys2, sizeof(sys2), "VODKA: %s  |  Peak VRAM: %llu / %llu MB  |  Peak RAM: %llu MB",
                      report.vodka.summary.c_str(),
                      static_cast<unsigned long long>(report.memory.peakVramMB),
                      static_cast<unsigned long long>(report.memory.vramBudgetMB),
                      static_cast<unsigned long long>(report.memory.peakRamMB));
        g.DrawString(toWide(sys1).c_str(), -1, &fSub, PointF(98.0f, 53.0f), &brSoft);
        g.DrawString(toWide(sys2).c_str(), -1, &fSub, PointF(98.0f, 72.0f), &brCyan);

        // Top-right Stability Grade Badge
        const auto& ov = report.overall;
        Color gCol = gradeColor(ov.stabilityGrade);
        SolidBrush brBadgeBg(Color(45, gCol.GetR(), gCol.GetG(), gCol.GetB()));
        fillRoundRect(g, W - 210.0f, 24.0f, 178.0f, 36.0f, 18.0f, brBadgeBg);
        strokeRoundRect(g, W - 210.0f, 24.0f, 178.0f, 36.0f, 18.0f, Pen(Color(150, gCol.GetR(), gCol.GetG(), gCol.GetB()), 1.2f));
        char badgeTxt[64];
        std::snprintf(badgeTxt, sizeof(badgeTxt), "GRADE %c  ·  %.1f%% SMOOTH", ov.stabilityGrade, ov.smoothFramePct);
        SolidBrush brBadgeTxt(gCol);
        g.DrawString(toWide(badgeTxt).c_str(), -1, &fLabel, RectF(W - 210.0f, 34.0f, 178.0f, 20.0f), &fmtCenter, &brBadgeTxt);

        // 5 Headline KPI Cards
        const float kpiY = 104.0f, kpiH = 100.0f, gap = 14.0f;
        const float cardW = (W - 64.0f - gap * 4.0f) / 5.0f;
        struct KpiItem { const char* lbl; char val[32]; char sub[48]; Color col; };
        KpiItem kpis[5] = {};
        kpis[0] = {"AVG FPS", "", "", fpsColor(ov.avgFps)};
        std::snprintf(kpis[0].val, 32, "%.1f", ov.avgFps);
        std::snprintf(kpis[0].sub, 48, "%.2f ms avg", ov.avgMs);

        kpis[1] = {"MEDIAN FPS", "", "", fpsColor(ov.medianFps)};
        std::snprintf(kpis[1].val, 32, "%.1f", ov.medianFps);
        std::snprintf(kpis[1].sub, 48, "%.2f ms p50", ov.medianMs);

        kpis[2] = {"1% LOW", "", "", fpsColor(ov.low1PctFps)};
        std::snprintf(kpis[2].val, 32, "%.1f", ov.low1PctFps);
        std::snprintf(kpis[2].sub, 48, "%.2f ms p99", ov.p99Ms);

        kpis[3] = {"0.1% LOW", "", "", fpsColor(ov.low01PctFps)};
        std::snprintf(kpis[3].val, 32, "%.1f", ov.low01PctFps);
        std::snprintf(kpis[3].sub, 48, "Worst %.1f ms", ov.maxMs);

        kpis[4] = {"HITCHES >50ms", "", "", ov.hitchesOver50ms == 0 ? Color(255, 62, 230, 139) : Color(255, 255, 209, 71)};
        std::snprintf(kpis[4].val, 32, "%zu", ov.hitchesOver50ms);
        std::snprintf(kpis[4].sub, 48, ">33ms: %zu  |  >100ms: %zu", ov.hitchesOver33ms, ov.hitchesOver100ms);

        for (int i = 0; i < 5; ++i) {
            float cx = 32.0f + i * (cardW + gap);
            fillRoundRect(g, cx, kpiY, cardW, kpiH, 10.0f, brCard);
            strokeRoundRect(g, cx, kpiY, cardW, kpiH, 10.0f, penBorder);
            SolidBrush accent(kpis[i].col);
            g.FillRectangle(&accent, cx + 10.0f, kpiY, cardW - 20.0f, 3.0f);
            g.DrawString(toWide(kpis[i].lbl).c_str(), -1, &fLabel, RectF(cx, kpiY + 12.0f, cardW, 18.0f), &fmtCenter, &brMuted);
            g.DrawString(toWide(kpis[i].val).c_str(), -1, &fKpi,   RectF(cx, kpiY + 30.0f, cardW, 42.0f), &fmtCenter, &accent);
            g.DrawString(toWide(kpis[i].sub).c_str(), -1, &fSmall, RectF(cx, kpiY + 75.0f, cardW, 18.0f), &fmtCenter, &brMuted);
        }

        // Frametime Timeline Chart
        const float chX = 32.0f, chY = 220.0f, chW = W - 64.0f, chH = 210.0f;
        fillRoundRect(g, chX, chY, chW, chH, 10.0f, brCard);
        strokeRoundRect(g, chX, chY, chW, chH, 10.0f, penBorder);
        g.DrawString(L"FRAMETIME TIMELINE (ms)", -1, &fLabel, PointF(chX + 16.0f, chY + 12.0f), &brCyan);

        char ftMeta[128];
        std::snprintf(ftMeta, sizeof(ftMeta), "Frames: %zu (%.1fs)  ·  Min %.2f ms  ·  p95 %.2f ms  ·  p99 %.2f ms  ·  %s",
                      ov.frameCount, ov.durationSec, ov.minMs, ov.p95Ms, ov.p99Ms, report.timingSource.c_str());
        g.DrawString(toWide(ftMeta).c_str(), -1, &fSmall, RectF(chX + 200.0f, chY + 10.0f, chW - 216.0f, 18.0f), &fmtRight, &brMuted);

        const float gx = chX + 16.0f, gy = chY + 36.0f, gw = chW - 32.0f, gh = chH - 50.0f;
        g.FillRectangle(&brWell, gx, gy, gw, gh);
        g.DrawRectangle(&penBorder, gx, gy, gw, gh);

        // Determine Y scale (at least 50ms, cap at 100ms for readability)
        float maxY = 50.0f;
        for (const auto& s : samples) {
            if (s.frametimeMs > maxY) maxY = (std::min)(100.0f, s.frametimeMs * 1.05f);
        }

        // 60 FPS (16.67ms) & 30 FPS (33.33ms) reference lines
        float y60 = gy + gh * (1.0f - 16.67f / maxY);
        float y30 = gy + gh * (1.0f - 33.33f / maxY);
        Pen pen60(Color(110, 62, 230, 139), 1.0f);
        Pen pen30(Color(110, 255, 209, 71), 1.0f);
        pen60.SetDashStyle(DashStyleDash);
        pen30.SetDashStyle(DashStyleDash);
        g.DrawLine(&pen60, gx, y60, gx + gw, y60);
        g.DrawLine(&pen30, gx, y30, gx + gw, y30);
        SolidBrush br60(Color(190, 62, 230, 139));
        SolidBrush br30(Color(190, 255, 209, 71));
        g.DrawString(L"60 FPS (16.7ms)", -1, &fLabel, PointF(gx + 6.0f, y60 - 15.0f), &br60);
        g.DrawString(L"30 FPS (33.3ms)", -1, &fLabel, PointF(gx + 6.0f, y30 - 15.0f), &br30);

        if (samples.size() >= 2) {
            size_t step = samples.size() > 600 ? (samples.size() / 600) : 1;
            std::vector<PointF> pts;
            pts.reserve(620);
            for (size_t i = 0; i < samples.size(); i += step) {
                float fx = gx + (static_cast<float>(i) / static_cast<float>(samples.size() - 1)) * gw;
                float fy = gy + gh - (std::min)(1.0f, samples[i].frametimeMs / maxY) * (gh - 4.0f) - 2.0f;
                pts.push_back(PointF(fx, fy));
            }
            if (pts.size() >= 2) {
                Pen linePen(Color(240, 44, 230, 255), 1.7f);
                g.DrawLines(&linePen, pts.data(), static_cast<INT>(pts.size()));
            }
        }

        // Per-Scene Breakdown Table with Visual Bars
        const float tbX = 32.0f, tbY = 446.0f, tbW = W - 64.0f;
        const float tbH = H - tbY - 26.0f;
        fillRoundRect(g, tbX, tbY, tbW, tbH, 10.0f, brCard);
        strokeRoundRect(g, tbX, tbY, tbW, tbH, 10.0f, penBorder);

        float hy = tbY + 14.0f;
        g.DrawString(L"SCENE",     -1, &fLabel, PointF(tbX + 18.0f, hy), &brCyan);
        g.DrawString(L"FPS BAR",   -1, &fLabel, PointF(tbX + 360.0f, hy), &brCyan);
        g.DrawString(L"AVG",       -1, &fLabel, RectF(tbX + 660.0f, hy, 70.0f, 18.0f), &fmtRight, &brCyan);
        g.DrawString(L"MEDIAN",    -1, &fLabel, RectF(tbX + 750.0f, hy, 70.0f, 18.0f), &fmtRight, &brCyan);
        g.DrawString(L"1% LOW",    -1, &fLabel, RectF(tbX + 840.0f, hy, 70.0f, 18.0f), &fmtRight, &brCyan);
        g.DrawString(L"0.1% LOW",  -1, &fLabel, RectF(tbX + 930.0f, hy, 75.0f, 18.0f), &fmtRight, &brCyan);
        g.DrawString(L"SMOOTH",    -1, &fLabel, RectF(tbX + 1020.0f, hy, 95.0f, 18.0f), &fmtRight, &brCyan);

        double barMax = 60.0;
        for (const auto& sr : report.scenes) {
            if (sr.stats.avgFps > barMax) barMax = sr.stats.avgFps * 1.12;
        }

        float ry = hy + 26.0f;
        SolidBrush brRowAlt(Color(120, 28, 37, 56));
        SolidBrush brBarBg(Color(255, 29, 38, 56));

        for (size_t i = 0; i < report.scenes.size(); ++i) {
            const auto& sr = report.scenes[i];
            if (i % 2 == 0) {
                g.FillRectangle(&brRowAlt, tbX + 10.0f, ry - 4.0f, tbW - 20.0f, 34.0f);
            }
            g.DrawString(toWide(sr.sceneName).c_str(), -1, &fTableBold, PointF(tbX + 18.0f, ry + 3.0f), &brWhite);

            // Visual FPS bar + white 1% low tick
            float bx = tbX + 360.0f, by = ry + 7.0f, bw = 270.0f, bh = 12.0f;
            float avgF = static_cast<float>((std::min)(1.0, sr.stats.avgFps / barMax));
            float lowF = static_cast<float>((std::min)(1.0, sr.stats.low1PctFps / barMax));
            fillRoundRect(g, bx, by, bw, bh, 4.0f, brBarBg);
            SolidBrush brBarFill(fpsColor(sr.stats.avgFps));
            if (bw * avgF > 6.0f) fillRoundRect(g, bx, by, bw * avgF, bh, 4.0f, brBarFill);
            g.FillRectangle(&brWhite, bx + bw * lowF, by - 2.0f, 2.0f, bh + 4.0f);

            char b[32];
            SolidBrush brAvg(fpsColor(sr.stats.avgFps));
            SolidBrush brLow1(fpsColor(sr.stats.low1PctFps));
            SolidBrush brLow01(fpsColor(sr.stats.low01PctFps));

            std::snprintf(b, sizeof(b), "%.1f", sr.stats.avgFps);
            g.DrawString(toWide(b).c_str(), -1, &fTableBold, RectF(tbX + 660.0f, ry + 3.0f, 70.0f, 22.0f), &fmtRight, &brAvg);
            std::snprintf(b, sizeof(b), "%.1f", sr.stats.medianFps);
            g.DrawString(toWide(b).c_str(), -1, &fTable,     RectF(tbX + 750.0f, ry + 3.0f, 70.0f, 22.0f), &fmtRight, &brSoft);
            std::snprintf(b, sizeof(b), "%.1f", sr.stats.low1PctFps);
            g.DrawString(toWide(b).c_str(), -1, &fTableBold, RectF(tbX + 840.0f, ry + 3.0f, 70.0f, 22.0f), &fmtRight, &brLow1);
            std::snprintf(b, sizeof(b), "%.1f", sr.stats.low01PctFps);
            g.DrawString(toWide(b).c_str(), -1, &fTable,     RectF(tbX + 930.0f, ry + 3.0f, 75.0f, 22.0f), &fmtRight, &brLow01);
            std::snprintf(b, sizeof(b), "%.1f%% (%c)", sr.stats.smoothFramePct, sr.stats.stabilityGrade);
            g.DrawString(toWide(b).c_str(), -1, &fTable,     RectF(tbX + 1020.0f, ry + 3.0f, 95.0f, 22.0f), &fmtRight, &brSoft);

            ry += 38.0f;
        }

        // Subtle footer watermark
        g.DrawString(L"github.com/pet3yy/ViceBenchmark", -1, &fLabel,
                     RectF(32.0f, H - 22.0f, W - 64.0f, 18.0f), &fmtRight, &brMuted);

        CLSID clsid{};
        if (getPngEncoderClsid(&clsid)) {
            savedOk = (bmp.Save(toWide(pngPath).c_str(), &clsid, nullptr) == Ok);
        }
    }

    GdiplusShutdown(token);
    return savedOk;
}

} // namespace vb
