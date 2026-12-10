#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>

namespace fog_overlay {

struct Pt2 {
    double x = 0.0;
    double y = 0.0;
};

inline void canonicalizeCorners(Pt2 c[4]) {
    Pt2 p[4] = {c[0], c[1], c[2], c[3]};
    std::sort(p, p + 4, [](const Pt2& a, const Pt2& b) {
        return (a.y != b.y) ? (a.y < b.y) : (a.x < b.x);
    });
    if (p[0].x > p[1].x) std::swap(p[0], p[1]); // TL, TR
    if (p[2].x > p[3].x) std::swap(p[2], p[3]); // BL, BR
    c[0] = p[0]; // TL (0, 0)
    c[1] = p[1]; // TR (11, 0)
    c[2] = p[3]; // BR (11, 11)
    c[3] = p[2]; // BL (0, 11)
}

struct Homography {
    // Maps normalized board coords (u, v) in [0, 11] x [0, 11] -> screen pixels (x, y)
    // x = (h[0]*u + h[1]*v + h[2]) / (h[6]*u + h[7]*v + 1)
    // y = (h[3]*u + h[4]*v + h[5]) / (h[6]*u + h[7]*v + 1)
    double h[8]{1, 0, 0, 0, 1, 0, 0, 0};
    Pt2 corners[4]{}; // TL, TR, BR, BL
    bool valid = false;

    bool fit(const Pt2 c[4]) {
        for (int i = 0; i < 4; ++i) corners[i] = c[i];
        canonicalizeCorners(corners);
        static constexpr double U[4] = {0.0, 11.0, 11.0, 0.0};
        static constexpr double V[4] = {0.0, 0.0, 11.0, 11.0};

        double A[8][9]{};
        for (int i = 0; i < 4; ++i) {
            const double u = U[i], v = V[i];
            const double x = corners[i].x, y = corners[i].y;

            // Row 2*i
            A[2 * i][0] = u;
            A[2 * i][1] = v;
            A[2 * i][2] = 1.0;
            A[2 * i][6] = -x * u;
            A[2 * i][7] = -x * v;
            A[2 * i][8] = x;

            // Row 2*i + 1
            A[2 * i + 1][3] = u;
            A[2 * i + 1][4] = v;
            A[2 * i + 1][5] = 1.0;
            A[2 * i + 1][6] = -y * u;
            A[2 * i + 1][7] = -y * v;
            A[2 * i + 1][8] = y;
        }

        // Gaussian elimination with partial pivoting
        for (int col = 0; col < 8; ++col) {
            int piv = col;
            double best = std::fabs(A[col][col]);
            for (int row = col + 1; row < 8; ++row) {
                double val = std::fabs(A[row][col]);
                if (val > best) {
                    best = val;
                    piv = row;
                }
            }
            if (best < 1e-9) {
                valid = false;
                return false;
            }
            if (piv != col) {
                for (int k = col; k < 9; ++k) std::swap(A[col][k], A[piv][k]);
            }
            const double inv = 1.0 / A[col][col];
            for (int k = col; k < 9; ++k) A[col][k] *= inv;
            for (int row = 0; row < 8; ++row) {
                if (row == col) continue;
                const double f = A[row][col];
                if (f == 0.0) continue;
                for (int k = col; k < 9; ++k) A[row][k] -= f * A[col][k];
            }
        }

        for (int i = 0; i < 8; ++i) h[i] = A[i][8];
        valid = true;
        return true;
    }

    Pt2 boardToScreen(double u, double v) const {
        const double denom = h[6] * u + h[7] * v + 1.0;
        if (std::fabs(denom) < 1e-9) return {0.0, 0.0};
        return {
            (h[0] * u + h[1] * v + h[2]) / denom,
            (h[3] * u + h[4] * v + h[5]) / denom
        };
    }

    void boundingBox(int& minX, int& minY, int& maxX, int& maxY, int pad = 8) const {
        if (!valid) {
            minX = minY = maxX = maxY = 0;
            return;
        }
        double x0 = corners[0].x, x1 = corners[0].x;
        double y0 = corners[0].y, y1 = corners[0].y;
        for (int i = 1; i < 4; ++i) {
            x0 = std::min(x0, corners[i].x);
            x1 = std::max(x1, corners[i].x);
            y0 = std::min(y0, corners[i].y);
            y1 = std::max(y1, corners[i].y);
        }
        minX = static_cast<int>(std::floor(x0)) - pad;
        minY = static_cast<int>(std::floor(y0)) - pad;
        maxX = static_cast<int>(std::ceil(x1)) + pad;
        maxY = static_cast<int>(std::ceil(y1)) + pad;
    }
};

inline std::string jsonEscapeSimple(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        if (static_cast<unsigned char>(c) >= 32) out.push_back(c);
    }
    return out;
}

inline bool saveCalibration(const std::string& path, const Pt2 corners[4],
                            const std::string& p0Pathway, const std::string& p1Pathway,
                            const std::string& windowTitle = "",
                            const Pt2* relCorners = nullptr, bool hasRel = false) {
    std::ofstream os(path, std::ios::trunc);
    if (!os) return false;
    os << "{\n"
       << "  \"p0Pathway\": \"" << jsonEscapeSimple(p0Pathway) << "\",\n"
       << "  \"p1Pathway\": \"" << jsonEscapeSimple(p1Pathway) << "\",\n"
       << "  \"windowTitle\": \"" << jsonEscapeSimple(windowTitle) << "\",\n"
       << "  \"hasRel\": " << (hasRel ? "true" : "false") << ",\n"
       << "  \"corners\": [\n";
    for (int i = 0; i < 4; ++i) {
        os << "    {\"x\": " << corners[i].x << ", \"y\": " << corners[i].y << "}"
           << (i < 3 ? "," : "") << "\n";
    }
    os << "  ]";
    if (hasRel && relCorners) {
        os << ",\n  \"relCorners\": [\n";
        for (int i = 0; i < 4; ++i) {
            os << "    {\"x\": " << relCorners[i].x << ", \"y\": " << relCorners[i].y << "}"
               << (i < 3 ? "," : "") << "\n";
        }
        os << "  ]";
    }
    os << "\n}\n";
    return true;
}

inline bool loadCalibration(const std::string& path, Pt2 corners[4],
                            std::string& p0Pathway, std::string& p1Pathway,
                            std::string* outWindowTitle = nullptr,
                            Pt2* outRelCorners = nullptr, bool* outHasRel = nullptr) {
    std::ifstream is(path);
    if (!is) return false;
    std::ostringstream ss;
    ss << is.rdbuf();
    const std::string txt = ss.str();

    auto findStr = [&](const std::string& key, std::string& out) {
        size_t pos = txt.find("\"" + key + "\"");
        if (pos == std::string::npos) return;
        pos = txt.find(':', pos);
        if (pos == std::string::npos) return;
        size_t q1 = txt.find('"', pos);
        size_t q2 = (q1 != std::string::npos) ? txt.find('"', q1 + 1) : std::string::npos;
        if (q1 != std::string::npos && q2 != std::string::npos) {
            out = txt.substr(q1 + 1, q2 - q1 - 1);
        }
    };
    findStr("p0Pathway", p0Pathway);
    findStr("p1Pathway", p1Pathway);
    if (outWindowTitle) findStr("windowTitle", *outWindowTitle);

    auto parseQuad = [&](const std::string& key, Pt2 dst[4]) -> bool {
        size_t pos = txt.find("\"" + key + "\"");
        if (pos == std::string::npos) return false;
        for (int i = 0; i < 4; ++i) {
            size_t xp = txt.find("\"x\"", pos);
            size_t yp = txt.find("\"y\"", pos);
            if (xp == std::string::npos || yp == std::string::npos) return false;
            size_t xc = txt.find(':', xp);
            size_t yc = txt.find(':', yp);
            if (xc == std::string::npos || yc == std::string::npos) return false;
            dst[i].x = std::stod(txt.substr(xc + 1));
            dst[i].y = std::stod(txt.substr(yc + 1));
            pos = yc + 1;
        }
        return true;
    };

    if (!parseQuad("corners", corners)) return false;
    canonicalizeCorners(corners);

    if (outHasRel && outRelCorners) {
        bool relFlag = (txt.find("\"hasRel\": true") != std::string::npos);
        *outHasRel = relFlag && parseQuad("relCorners", outRelCorners);
        if (*outHasRel) canonicalizeCorners(outRelCorners);
    }
    return true;
}

} // namespace fog_overlay
