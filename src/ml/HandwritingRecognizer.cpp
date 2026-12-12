#include "ml/HandwritingRecognizer.h"

#include "model/Beautifier.h"

#include <QFile>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QTextStream>
#include <onnxruntime_cxx_api.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace judanotes {

struct HandwritingRecognizer::Impl {
    Ort::Env env{ORT_LOGGING_LEVEL_ERROR, "judanotes_htr"};
    std::unique_ptr<Ort::Session> session;
    QString inputName;
    QString outputName;
    QVector<QString> vocab;
    bool ready = false;
};

namespace {

struct LineGroup {
    QVector<Stroke> strokes;
    QRectF bounds;
    double medianBaseY = 0.0;
    double estCapHeight = 12.0;
};

double medianVal(QVector<double> vals) {
    if (vals.isEmpty()) {
        return 0.0;
    }
    std::sort(vals.begin(), vals.end());
    const int n = vals.size();
    return (n % 2 == 1) ? vals[n / 2] : 0.5 * (vals[n / 2 - 1] + vals[n / 2]);
}

QVector<LineGroup> groupStrokesIntoLines(const QVector<Stroke>& input) {
    struct Entry {
        Stroke stroke;
        QRectF box;
    };
    QVector<Entry> entries;
    for (const auto& s : input) {
        if (s.isShape || s.isHighlighter || s.layer == 0 || s.points.isEmpty()) {
            continue;
        }
        entries.push_back({s, s.boundingBox()});
    }
    if (entries.isEmpty()) {
        return {};
    }

    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        if (std::abs(a.box.center().y() - b.box.center().y()) > 8.0) {
            return a.box.center().y() < b.box.center().y();
        }
        return a.box.left() < b.box.left();
    });

    QVector<LineGroup> groups;
    for (const auto& e : entries) {
        int bestIdx = -1;
        double bestScore = 1e9;
        for (int i = 0; i < groups.size(); ++i) {
            const QRectF& gb = groups[i].bounds;
            const double lineH = std::max(14.0, gb.height());
            const double vertOverlap = std::min(gb.bottom(), e.box.bottom()) - std::max(gb.top(), e.box.top());
            const double centerDist = std::abs(e.box.center().y() - gb.center().y());
            if (vertOverlap > -lineH * 0.28 || centerDist < lineH * 0.62) {
                if (centerDist < bestScore) {
                    bestScore = centerDist;
                    bestIdx = i;
                }
            }
        }
        if (bestIdx >= 0) {
            groups[bestIdx].strokes.push_back(e.stroke);
            groups[bestIdx].bounds = groups[bestIdx].bounds.united(e.box);
        } else {
            LineGroup g;
            g.strokes.push_back(e.stroke);
            g.bounds = e.box;
            groups.push_back(std::move(g));
        }
    }

    std::sort(groups.begin(), groups.end(), [](const LineGroup& a, const LineGroup& b) {
        return a.bounds.center().y() < b.bounds.center().y();
    });

    for (auto& g : groups) {
        QVector<double> bottoms;
        QVector<double> heights;
        for (const auto& s : g.strokes) {
            const QRectF b = s.boundingBox();
            if (b.height() >= 5.0 || b.width() >= 5.0) {
                bottoms.push_back(b.bottom());
                heights.push_back(b.height());
            }
        }
        g.medianBaseY = bottoms.isEmpty() ? g.bounds.bottom() : medianVal(bottoms);
        const double medH = heights.isEmpty() ? g.bounds.height() : medianVal(heights);
        // Preserve natural size for small handwriting (down to 4.5 pt) instead of inflating it.
        g.estCapHeight = std::clamp(std::max(medH * 0.88, g.bounds.height() * 0.66), 4.5, 42.0);
    }

    return groups;
}

QImage rasterizeLineForOcr(const QVector<Stroke>& strokes, const QRectF& bounds) {
    constexpr int kModelHeight = 48;
    constexpr int kInnerHeight = 36;
    constexpr int kPadX = 12;

    double ptMinX = 1e18, ptMinY = 1e18, ptMaxX = -1e18, ptMaxY = -1e18;
    for (const auto& s : strokes) {
        for (const auto& pt : s.points) {
            ptMinX = std::min(ptMinX, pt.x);
            ptMinY = std::min(ptMinY, pt.y);
            ptMaxX = std::max(ptMaxX, pt.x);
            ptMaxY = std::max(ptMaxY, pt.y);
        }
    }
    const double tightW = (ptMaxX >= ptMinX) ? (ptMaxX - ptMinX) : bounds.width();
    const double tightH = (ptMaxY >= ptMinY) ? (ptMaxY - ptMinY) : bounds.height();
    const bool tinySingleMark = (strokes.size() <= 2 && tightH <= 7.8 && tightW <= 7.8);
    const double srcW = std::max(8.0, bounds.width());
    const double srcH = std::max(8.0, bounds.height());
    const double scale = tinySingleMark ? std::min(2.6, kInnerHeight / srcH) : (kInnerHeight / srcH);
    const int contentW = std::max(24, static_cast<int>(std::ceil(srcW * scale)));
    const int totalW = std::max(64, ((contentW + 2 * kPadX + 7) / 8) * 8);

    QImage img(totalW, kModelHeight, QImage::Format_RGB888);
    img.fill(Qt::white);

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    const double offsetY = tinySingleMark
                               ? std::max(6.0, kModelHeight - 8.0 - srcH * scale)
                               : 0.5 * (kModelHeight - srcH * scale);
    p.translate(kPadX - bounds.left() * scale, offsetY - bounds.top() * scale);

    const double penWidthPage = std::clamp(2.5 / scale, 1.0, 6.0);
    p.scale(scale, scale);

    for (const auto& raw : strokes) {
        const auto pts = Beautifier::smoothStroke(raw.points, 1);
        if (pts.isEmpty()) {
            continue;
        }
        QPen pen(Qt::black, penWidthPage, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(pen);
        if (pts.size() == 1) {
            p.setBrush(Qt::black);
            p.setPen(Qt::NoPen);
            p.drawEllipse(QPointF(pts[0].x, pts[0].y), penWidthPage * 0.55, penWidthPage * 0.55);
            continue;
        }
        QPainterPath path;
        path.moveTo(pts[0].x, pts[0].y);
        for (int i = 1; i < pts.size(); ++i) {
            path.lineTo(pts[i].x, pts[i].y);
        }
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }
    p.end();
    return img;
}

}  // namespace

HandwritingRecognizer::HandwritingRecognizer() : m_impl(std::make_unique<Impl>()) {}
HandwritingRecognizer::~HandwritingRecognizer() = default;

bool HandwritingRecognizer::initialize(const QString& modelPath, const QString& dictPath, QString* errorOut) {
    m_impl->ready = false;
    m_impl->vocab.clear();

    QFile df(dictPath);
    if (!df.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (errorOut) {
            *errorOut = QStringLiteral("No se pudo abrir diccionario HTR: %1").arg(dictPath);
        }
        return false;
    }
    m_impl->vocab.push_back(QString());  // index 0 = CTC blank
    QTextStream in(&df);
    while (!in.atEnd()) {
        m_impl->vocab.push_back(in.readLine());
    }
    m_impl->vocab.push_back(QStringLiteral(" "));  // trailing space class

    try {
        Ort::SessionOptions opts;
        opts.SetIntraOpNumThreads(2);
        opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_EXTENDED);
        m_impl->session = std::make_unique<Ort::Session>(m_impl->env, modelPath.toUtf8().constData(), opts);

        Ort::AllocatorWithDefaultOptions alloc;
        m_impl->inputName = QString::fromUtf8(m_impl->session->GetInputNameAllocated(0, alloc).get());
        m_impl->outputName = QString::fromUtf8(m_impl->session->GetOutputNameAllocated(0, alloc).get());
        m_impl->ready = true;
        return true;
    } catch (const Ort::Exception& e) {
        if (errorOut) {
            *errorOut = QString::fromUtf8(e.what());
        }
        m_impl->session.reset();
        return false;
    }
}

bool HandwritingRecognizer::isReady() const {
    return m_impl && m_impl->ready && m_impl->session != nullptr;
}

QString HandwritingRecognizer::recognizeSingleLine(const QVector<Stroke>& lineStrokes, float* confidenceOut) const {
    if (!isReady() || lineStrokes.isEmpty()) {
        return {};
    }
    QRectF bounds;
    for (const auto& s : lineStrokes) {
        if (!s.points.isEmpty()) {
            bounds = bounds.isEmpty() ? s.boundingBox() : bounds.united(s.boundingBox());
        }
    }
    if (bounds.isEmpty()) {
        return {};
    }

    const QImage img = rasterizeLineForOcr(lineStrokes, bounds);
    const int H = img.height();
    const int W = img.width();
    std::vector<float> input(static_cast<size_t>(3) * H * W);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const QRgb px = img.pixel(x, y);
            input[0 * H * W + y * W + x] = (qBlue(px) / 255.0f - 0.5f) / 0.5f;
            input[1 * H * W + y * W + x] = (qGreen(px) / 255.0f - 0.5f) / 0.5f;
            input[2 * H * W + y * W + x] = (qRed(px) / 255.0f - 0.5f) / 0.5f;
        }
    }

    try {
        const std::array<int64_t, 4> dims = {1, 3, H, W};
        auto mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        auto inTensor = Ort::Value::CreateTensor<float>(mem, input.data(), input.size(), dims.data(), dims.size());

        const QByteArray inBytes = m_impl->inputName.toUtf8();
        const QByteArray outBytes = m_impl->outputName.toUtf8();
        const char* inNames[] = {inBytes.constData()};
        const char* outNames[] = {outBytes.constData()};

        auto outs = m_impl->session->Run(Ort::RunOptions{nullptr}, inNames, &inTensor, 1, outNames, 1);
        const auto shape = outs[0].GetTensorTypeAndShapeInfo().GetShape();
        if (shape.size() != 3) {
            return {};
        }
        const int T = static_cast<int>(shape[1]);
        const int C = static_cast<int>(shape[2]);
        const float* probs = outs[0].GetTensorData<float>();

        QString decoded;
        int prevId = 0;
        double confSum = 0.0;
        int confCount = 0;

        for (int t = 0; t < T; ++t) {
            int bestId = 0;
            float bestProb = probs[t * C];
            for (int c = 1; c < C; ++c) {
                const float p = probs[t * C + c];
                if (p > bestProb) {
                    bestProb = p;
                    bestId = c;
                }
            }
            if (bestId != 0 && bestId != prevId && bestId < m_impl->vocab.size()) {
                decoded += m_impl->vocab[bestId];
                confSum += bestProb;
                ++confCount;
            }
            prevId = bestId;
        }

        if (confidenceOut) {
            *confidenceOut = (confCount > 0) ? static_cast<float>(confSum / confCount) : 0.0f;
        }
        return decoded.trimmed();
    } catch (const Ort::Exception&) {
        return {};
    }
}

QVector<RecognizedLine> HandwritingRecognizer::recognizeStrokes(const QVector<Stroke>& strokes) const {
    QVector<RecognizedLine> out;
    if (!isReady()) {
        return out;
    }
    const auto groups = groupStrokesIntoLines(strokes);
    for (const auto& g : groups) {
        float conf = 0.0f;
        const QString text = recognizeSingleLine(g.strokes, &conf);
        if (text.isEmpty()) {
            continue;
        }
        RecognizedLine rl;
        rl.text = Beautifier::normalizeHandwrittenCase(text);
        rl.bounds = g.bounds;
        rl.baselineY = g.medianBaseY;
        rl.estimatedCapHeight = g.estCapHeight;
        rl.confidence = conf;
        for (const auto& s : g.strokes) {
            rl.strokeIds.push_back(s.id);
        }
        out.push_back(std::move(rl));
    }
    return out;
}

}  // namespace judanotes
