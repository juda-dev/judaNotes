#include "ml/MathRecognizer.h"

#include "model/MathLayout.h"

#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <onnxruntime_cxx_api.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <vector>

namespace judanotes {

namespace {

constexpr int kModelInputSize = 384;
constexpr int kMaxDecodeSteps = 64;
constexpr int64_t kBosId = 1;
constexpr int64_t kEosId = 2;

QString tryRecognizeSingleSimpleStroke(const Stroke& stroke) {
    if (stroke.points.size() < 2) {
        return {};
    }
    const auto& pts = stroke.points;
    double minX = pts[0].x, maxX = minX, minY = pts[0].y, maxY = minY;
    for (const auto& pt : pts) {
        minX = std::min(minX, pt.x);
        maxX = std::max(maxX, pt.x);
        minY = std::min(minY, pt.y);
        maxY = std::max(maxY, pt.y);
    }
    const double netW = maxX - minX;
    const double netH = maxY - minY;
    const QPointF firstPt(pts.first().x, pts.first().y);
    const QPointF lastPt(pts.last().x, pts.last().y);
    const double endDist = std::hypot(lastPt.x() - firstPt.x(), lastPt.y() - firstPt.y());

    // Straight horizontal bar / minus sign
    if (netW >= 7.0 && netH <= std::max(3.6, netW * 0.22) && endDist >= netW * 0.78) {
        return QStringLiteral("-");
    }

    // Isolated straight vertical stroke -> digit '1' (only when genuinely straight, never curved '(' or ')')
    if (netH >= 10.0 && netW <= 2.4 && endDist >= netH * 0.92) {
        return QStringLiteral("1");
    }

    // Smooth tall opening/closing parenthesis: '(' or ')' (strict bilateral C-arc & monotonic Y so '1' and '9' never match)
    if (netH >= 10.0 && netW >= std::max(2.6, netH * 0.14) && netH >= netW * 1.45 && pts.size() >= 3 &&
        endDist >= netH * 0.65 && std::abs(firstPt.y() - lastPt.y()) >= netH * 0.70) {
        const bool goingDown = (lastPt.y() >= firstPt.y());
        bool monotonicY = true;
        for (int i = 1; i < pts.size(); ++i) {
            const double dyStep = pts[i].y - pts[i - 1].y;
            if (goingDown ? (dyStep < -2.2) : (dyStep > 2.2)) {
                monotonicY = false;
                break;
            }
        }
        if (monotonicY) {
            const QPointF topPt = (firstPt.y() < lastPt.y()) ? firstPt : lastPt;
            const QPointF botPt = (firstPt.y() < lastPt.y()) ? lastPt : firstPt;
            const double dySpan = std::max(1.0, botPt.y() - topPt.y());

            double minMidDev = 0.0;
            double maxMidDev = 0.0;
            double minAnyDev = 0.0;
            double maxAnyDev = 0.0;
            double minMidX = 1e18;
            double maxMidX = -1e18;
            for (const auto& pt : pts) {
                const double t = (pt.y - topPt.y()) / dySpan;
                const double chordX = topPt.x() + t * (botPt.x() - topPt.x());
                const double dev = pt.x - chordX;
                minAnyDev = std::min(minAnyDev, dev);
                maxAnyDev = std::max(maxAnyDev, dev);
                if (t >= 0.22 && t <= 0.78) {
                    minMidDev = std::min(minMidDev, dev);
                    maxMidDev = std::max(maxMidDev, dev);
                    minMidX = std::min(minMidX, pt.x);
                    maxMidX = std::max(maxMidX, pt.x);
                }
            }
            const double bowThresh = std::max(2.0, netW * 0.34);
            const double oppositeTol = std::max(1.2, netW * 0.18);
            const double endBendMin = std::max(1.8, netW * 0.35);
            if (-minMidDev >= bowThresh && maxAnyDev <= oppositeTol &&
                (topPt.x() - minMidX) >= endBendMin && (botPt.x() - minMidX) >= endBendMin) {
                return QStringLiteral("(");
            }
            if (maxMidDev >= bowThresh && -minAnyDev <= oppositeTol &&
                (maxMidX - topPt.x()) >= endBendMin && (maxMidX - botPt.x()) >= endBendMin) {
                return QStringLiteral(")");
            }
        }
    }
    return {};
}

QString tryRecognizeSimpleMathStroke(const QVector<Stroke>& blockStrokes) {
    if (blockStrokes.size() == 1) {
        return tryRecognizeSingleSimpleStroke(blockStrokes[0]);
    }
    if (blockStrokes.size() == 2) {
        const QRectF b0 = blockStrokes[0].boundingBox();
        const QRectF b1 = blockStrokes[1].boundingBox();
        const bool s0Left = b0.center().x() <= b1.center().x();
        const Stroke& leftSt = s0Left ? blockStrokes[0] : blockStrokes[1];
        const Stroke& rightSt = s0Left ? blockStrokes[1] : blockStrokes[0];
        const QRectF& lBox = s0Left ? b0 : b1;
        const QRectF& rBox = s0Left ? b1 : b0;
        const double gap = rBox.left() - lBox.right();
        const double vOverlap = std::min(lBox.bottom(), rBox.bottom()) - std::max(lBox.top(), rBox.top());
        const double minH = std::max(1.0, std::min(lBox.height(), rBox.height()));
        if (gap >= 3.0 && vOverlap >= minH * 0.45 &&
            tryRecognizeSingleSimpleStroke(leftSt) == QStringLiteral("(") &&
            tryRecognizeSingleSimpleStroke(rightSt) == QStringLiteral(")")) {
            return QStringLiteral("()");
        }
    }
    return {};
}

QVector<QVector<int>> clusterEquationBlocks(const QVector<Stroke>& strokes) {
    const int n = static_cast<int>(strokes.size());
    if (n <= 0) {
        return {};
    }
    QVector<QRectF> boxes(n);
    for (int i = 0; i < n; ++i) {
        boxes[i] = strokes[i].boundingBox();
    }

    std::vector<int> parent(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) parent[i] = i;
    auto findRoot = [&](int x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };
    auto unite = [&](int a, int b) {
        a = findRoot(a);
        b = findRoot(b);
        if (a != b) parent[b] = a;
    };

    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            const QRectF& a = boxes[i];
            const QRectF& b = boxes[j];
            const double dx = std::max(0.0, std::max(a.left() - b.right(), b.left() - a.right()));
            const double dy = std::max(0.0, std::max(a.top() - b.bottom(), b.top() - a.bottom()));
            const double hOverlap = std::min(a.right(), b.right()) - std::max(a.left(), b.left());
            const double vOverlap = std::min(a.bottom(), b.bottom()) - std::max(a.top(), b.top());

            // Same equation if: overlapping/adjacent horizontally on same band, OR
            // vertically stacked within the same column (e.g. fraction num/den, integral limits, superscripts).
            const double rowGap = std::clamp(std::max(a.height(), b.height()) * 1.30, 18.0, 32.0);
            const bool closeSameRow = (vOverlap >= -10.0) && (dx <= rowGap);
            const bool stackedSameCol = (hOverlap >= -8.0) && (dy <= 26.0);
            if (closeSameRow || stackedSameCol || (dx <= 14.0 && dy <= 14.0)) {
                unite(i, j);
            }
        }
    }

    QHash<int, QVector<int>> groups;
    for (int i = 0; i < n; ++i) {
        groups[findRoot(i)].push_back(i);
    }

    QVector<QVector<int>> out;
    out.reserve(groups.size());
    for (auto it = groups.begin(); it != groups.end(); ++it) {
        out.push_back(it.value());
    }
    std::sort(out.begin(), out.end(), [&](const QVector<int>& ga, const QVector<int>& gb) {
        return boxes[ga.first()].top() < boxes[gb.first()].top();
    });
    return out;
}

QImage rasterizeMathBlock(const QVector<Stroke>& blockStrokes, const QRectF& box) {
    QImage img(kModelInputSize, kModelInputSize, QImage::Format_RGB888);
    img.fill(Qt::white);
    if (blockStrokes.isEmpty() || box.width() < 1.0 || box.height() < 1.0) {
        return img;
    }

    const double usable = kModelInputSize - 40.0;
    const bool isSmallCompact = (box.width() < 75.0 && box.height() < 75.0);
    const double maxTargetSpan = isSmallCompact ? (usable * 0.56) : usable;
    const double maxScale = isSmallCompact ? 4.8 : 3.8;
    const double scale = std::min({maxScale,
                                   maxTargetSpan / std::max(8.0, box.width()),
                                   maxTargetSpan / std::max(8.0, box.height())});
    const double drawW = box.width() * scale;
    const double drawH = box.height() * scale;
    const double offX = 0.5 * (kModelInputSize - drawW) - box.left() * scale;
    const double offY = 0.5 * (kModelInputSize - drawH) - box.top() * scale;

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    const double strokePx = std::clamp(2.3 + 0.32 * scale, 2.4, 4.4);
    QPen pen(Qt::black, strokePx, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);

    for (const auto& s : blockStrokes) {
        if (s.points.isEmpty()) {
            continue;
        }
        if (s.points.size() == 1) {
            p.setBrush(Qt::black);
            p.drawEllipse(QPointF(s.points[0].x * scale + offX, s.points[0].y * scale + offY), strokePx * 0.55, strokePx * 0.55);
            p.setBrush(Qt::NoBrush);
            continue;
        }
        QPainterPath path;
        path.moveTo(s.points[0].x * scale + offX, s.points[0].y * scale + offY);
        for (int i = 1; i < s.points.size(); ++i) {
            path.lineTo(s.points[i].x * scale + offX, s.points[i].y * scale + offY);
        }
        p.drawPath(path);
    }
    return img;
}

double estimateMathFontSize(const QString& latex, const QRectF& box) {
    const bool tall2D = latex.contains(QStringLiteral("\\frac")) ||
                        latex.contains(QStringLiteral("\\dfrac")) ||
                        latex.contains(QStringLiteral("\\sum")) ||
                        latex.contains(QStringLiteral("\\prod")) ||
                        latex.contains(QStringLiteral("\\lim")) ||
                        latex.contains(QStringLiteral("\\begin{")) ||
                        latex.contains(QStringLiteral("\\int_")) ||
                        latex.contains(QStringLiteral("\\int^"));
    const double divisor = tall2D ? 2.50 : 1.40;
    return std::clamp(box.height() / divisor, 6.5, 34.0);
}

}  // namespace

struct MathRecognizer::Impl {
    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "judanotes-math"};
    std::unique_ptr<Ort::Session> encoder;
    std::unique_ptr<Ort::Session> decoder;
    QString encInName;
    QString encOutName;
    QString decInIdsName;
    QString decInEncName;
    QString decOutLogitsName;
    QVector<QString> idToToken;
    QVector<bool> blockedToken;
    std::mutex mutex;
    bool ready = false;
};

MathRecognizer::MathRecognizer() : m_impl(std::make_unique<Impl>()) {}
MathRecognizer::~MathRecognizer() = default;

bool MathRecognizer::isReady() const {
    return m_impl && m_impl->ready;
}

bool MathRecognizer::initialize(const QString& modelDir, QString* errorOut) {
    const QString encPath = modelDir + QStringLiteral("/encoder_model.onnx");
    const QString decPath = modelDir + QStringLiteral("/decoder_model.onnx");
    const QString tokPath = modelDir + QStringLiteral("/tokenizer.json");

    QFile tokFile(tokPath);
    if (!tokFile.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = QStringLiteral("No se encontró tokenizer matemático: %1").arg(tokPath);
        return false;
    }
    const QJsonObject vocabObj = QJsonDocument::fromJson(tokFile.readAll())
                                     .object()
                                     .value(QStringLiteral("model"))
                                     .toObject()
                                     .value(QStringLiteral("vocab"))
                                     .toObject();
    if (vocabObj.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Vocabulario matemático vacío en tokenizer.json");
        return false;
    }

    int maxId = 0;
    for (auto it = vocabObj.constBegin(); it != vocabObj.constEnd(); ++it) {
        maxId = std::max(maxId, it.value().toInt());
    }
    m_impl->idToToken.resize(maxId + 1);
    m_impl->blockedToken.fill(false, maxId + 1);
    static const QSet<QString> kExoticBlockedTokens = {
        QStringLiteral("forall"), QStringLiteral("exists"), QStringLiteral("nexists"),
        QStringLiteral("vee"), QStringLiteral("bigvee"), QStringLiteral("curlyvee"), QStringLiteral("veebar"),
        QStringLiteral("lor"), QStringLiteral("parallel"), QStringLiteral("Breve"),
        QStringLiteral("mathcal"), QStringLiteral("mathfrak"),
        QStringLiteral("zeta"), QStringLiteral("varsigma"), QStringLiteral("varkappa"),
        QStringLiteral("otimes"), QStringLiteral("bigotimes"), QStringLiteral("oplus"), QStringLiteral("bigoplus"),
        QStringLiteral("odot"), QStringLiteral("bigodot"),
        QStringLiteral("fbox"), QStringLiteral("fboxsep"), QStringLiteral("boxed"),
        QStringLiteral("hspace"), QStringLiteral("vspace"), QStringLiteral("picture"), QStringLiteral("unitlength"),
        QStringLiteral("vphantom"), QStringLiteral("phantom"), QStringLiteral("makebox"), QStringLiteral("framebox"),
        QStringLiteral("vdots"), QStringLiteral("ddots"), QStringLiteral("vdotswithin"),
        QStringLiteral("emptyset"), QStringLiteral("varnothing"), QStringLiteral("aleph"), QStringLiteral("wp"),
        QStringLiteral("underset"), QStringLiteral("overset"), QStringLiteral("overunderset"), QStringLiteral("substack"),
        QStringLiteral("xrightarrow"), QStringLiteral("xRightarrow"),
        QStringLiteral("langle"), QStringLiteral("rangle"), QStringLiteral("quad"), QStringLiteral("qquad"),
        QStringLiteral("limits"), QStringLiteral("nolimits"),
    };
    for (auto it = vocabObj.constBegin(); it != vocabObj.constEnd(); ++it) {
        const int id = it.value().toInt();
        if (id >= 0 && id < m_impl->idToToken.size()) {
            m_impl->idToToken[id] = it.key();
            if (kExoticBlockedTokens.contains(it.key())) {
                m_impl->blockedToken[id] = true;
            }
        }
    }

    try {
        Ort::SessionOptions opts;
        opts.SetIntraOpNumThreads(4);
        opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);

        m_impl->encoder = std::make_unique<Ort::Session>(m_impl->env, encPath.toUtf8().constData(), opts);
        m_impl->decoder = std::make_unique<Ort::Session>(m_impl->env, decPath.toUtf8().constData(), opts);

        Ort::AllocatorWithDefaultOptions alloc;
        m_impl->encInName = QString::fromUtf8(m_impl->encoder->GetInputNameAllocated(0, alloc).get());
        m_impl->encOutName = QString::fromUtf8(m_impl->encoder->GetOutputNameAllocated(0, alloc).get());

        for (size_t i = 0; i < m_impl->decoder->GetInputCount(); ++i) {
            const QString n = QString::fromUtf8(m_impl->decoder->GetInputNameAllocated(i, alloc).get());
            if (n.contains(QStringLiteral("input_ids"))) {
                m_impl->decInIdsName = n;
            } else {
                m_impl->decInEncName = n;
            }
        }
        m_impl->decOutLogitsName = QString::fromUtf8(m_impl->decoder->GetOutputNameAllocated(0, alloc).get());
        m_impl->ready = true;
        return true;
    } catch (const Ort::Exception& e) {
        m_impl->ready = false;
        if (errorOut) *errorOut = QString::fromUtf8(e.what());
        return false;
    }
}

QVector<RecognizedMath> MathRecognizer::recognizeStrokes(const QVector<Stroke>& strokes,
                                                         const HandwritingRecognizer* fallbackHtr) {
    QVector<RecognizedMath> results;
    if (!isReady() || strokes.isEmpty()) {
        return results;
    }

    QVector<Stroke> ink;
    for (const auto& s : strokes) {
        if (s.layer != 0 && !s.isHighlighter && !s.isShape && !s.points.isEmpty()) {
            ink.push_back(s);
        }
    }
    if (ink.isEmpty()) {
        return results;
    }

    const QVector<QVector<int>> clusters = clusterEquationBlocks(ink);
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);

    const QByteArray encInBytes = m_impl->encInName.toUtf8();
    const QByteArray encOutBytes = m_impl->encOutName.toUtf8();
    const QByteArray decIdsBytes = m_impl->decInIdsName.toUtf8();
    const QByteArray decEncBytes = m_impl->decInEncName.toUtf8();
    const QByteArray decOutBytes = m_impl->decOutLogitsName.toUtf8();

    for (const QVector<int>& idxs : clusters) {
        QVector<Stroke> blockStrokes;
        QVector<uint64_t> ids;
        QRectF box;
        for (int idx : idxs) {
            blockStrokes.push_back(ink[idx]);
            ids.push_back(ink[idx].id);
            const QRectF sb = ink[idx].boundingBox();
            box = box.isEmpty() ? sb : box.united(sb);
        }

        // Fast geometric recognition for isolated delimiters and bars (zero ONNX latency/hallucinations).
        const QString fastLatex = tryRecognizeSimpleMathStroke(blockStrokes);
        if (!fastLatex.isEmpty()) {
            RecognizedMath rm;
            rm.latex = fastLatex;
            rm.bounds = box;
            rm.estimatedFontSize = estimateMathFontSize(fastLatex, box);
            rm.strokeIds = std::move(ids);
            results.push_back(std::move(rm));
            continue;
        }

        const QImage img = rasterizeMathBlock(blockStrokes, box);
        std::vector<float> pix(3 * kModelInputSize * kModelInputSize);
        for (int y = 0; y < kModelInputSize; ++y) {
            const uchar* line = img.constScanLine(y);
            for (int x = 0; x < kModelInputSize; ++x) {
                for (int c = 0; c < 3; ++c) {
                    pix[c * kModelInputSize * kModelInputSize + y * kModelInputSize + x] =
                        (line[x * 3 + c] / 255.0f - 0.5f) / 0.5f;
                }
            }
        }

        std::array<int64_t, 4> encShape{1, 3, kModelInputSize, kModelInputSize};
        Ort::Value encIn = Ort::Value::CreateTensor<float>(mem, pix.data(), pix.size(), encShape.data(), 4);
        const char* eIn[] = {encInBytes.constData()};
        const char* eOut[] = {encOutBytes.constData()};
        auto encOuts = m_impl->encoder->Run(Ort::RunOptions{nullptr}, eIn, &encIn, 1, eOut, 1);
        auto encOutShape = encOuts[0].GetTensorTypeAndShapeInfo().GetShape();
        const size_t encCount = static_cast<size_t>(encOutShape[0] * encOutShape[1] * encOutShape[2]);
        float* encData = encOuts[0].GetTensorMutableData<float>();

        std::vector<int64_t> seq;
        seq.reserve(kMaxDecodeSteps + 1);
        seq.push_back(kBosId);
        const char* dIn[] = {decIdsBytes.constData(), decEncBytes.constData()};
        const char* dOut[] = {decOutBytes.constData()};

        int repeatRun = 0;
        int64_t prevTok = -1;
        bool abortedByLoop = false;
        for (int step = 0; step < kMaxDecodeSteps; ++step) {
            std::array<int64_t, 2> idsShape{1, static_cast<int64_t>(seq.size())};
            std::array<Ort::Value, 2> dInputs = {
                Ort::Value::CreateTensor<int64_t>(mem, seq.data(), seq.size(), idsShape.data(), 2),
                Ort::Value::CreateTensor<float>(mem, encData, encCount, encOutShape.data(), encOutShape.size()),
            };
            auto dOuts = m_impl->decoder->Run(Ort::RunOptions{nullptr}, dIn, dInputs.data(), 2, dOut, 1);
            auto logitsShape = dOuts[0].GetTensorTypeAndShapeInfo().GetShape();
            const int64_t T = logitsShape[1];
            const int64_t V = logitsShape[2];
            const float* lastLogits = dOuts[0].GetTensorData<float>() + (T - 1) * V;
            int64_t nextId = kEosId;
            float bestLogit = -1e30f;
            const int64_t safeV = std::min<int64_t>(V, m_impl->blockedToken.size());
            for (int64_t v = 0; v < safeV; ++v) {
                if (m_impl->blockedToken[v]) {
                    continue;
                }
                if (lastLogits[v] > bestLogit) {
                    bestLogit = lastLogits[v];
                    nextId = v;
                }
            }
            if (nextId == kEosId) {
                break;
            }
            seq.push_back(nextId);
            if (nextId == prevTok) {
                if (++repeatRun >= 4) {
                    // Trim hallucinated repeating tail (e.g. \qquad \qquad \qquad)
                    seq.resize(seq.size() - static_cast<size_t>(repeatRun));
                    abortedByLoop = true;
                    break;
                }
            } else {
                repeatRun = 0;
                prevTok = nextId;
            }
            const size_t sz = seq.size();
            if (sz >= 9 &&
                seq[sz - 1] == seq[sz - 3] && seq[sz - 3] == seq[sz - 5] &&
                seq[sz - 2] == seq[sz - 4] && seq[sz - 4] == seq[sz - 6]) {
                seq.resize(sz - 4);
                abortedByLoop = true;
                break;
            }
        }

        QString raw;
        for (size_t k = 1; k < seq.size(); ++k) {
            const int64_t id = seq[k];
            if (id <= 4 || id >= m_impl->idToToken.size()) {
                continue;
            }
            raw += m_impl->idToToken[id];
        }
        raw.replace(QString::fromUtf8("\xC4\xA0"), QStringLiteral(" "));
        raw.replace(QString::fromUtf8("\xC4\x8A"), QStringLiteral("\n"));

        QString cleanLatex = MathLayout::normalizeLatex(raw);
        const bool isEmptyMatrix = (cleanLatex.contains(QStringLiteral("\\begin{matrix}")) ||
                                    cleanLatex.contains(QStringLiteral("\\begin{array}"))) &&
                                   (cleanLatex.contains(QStringLiteral("{}")) || cleanLatex.contains(QStringLiteral("\\begin{matrix} &")));
        const bool isExoticGarbage = cleanLatex.contains(QStringLiteral("\\boxed")) ||
                                     cleanLatex.contains(QStringLiteral("\\fbox")) ||
                                     cleanLatex.contains(QStringLiteral("\\vphantom")) ||
                                     cleanLatex.contains(QStringLiteral("\\unitlength")) ||
                                     cleanLatex.contains(QStringLiteral("\\begin{picture}")) ||
                                     cleanLatex.contains(QStringLiteral("\\put(")) ||
                                     cleanLatex.contains(QStringLiteral("\\line(")) ||
                                     cleanLatex.contains(QStringLiteral("\\hspace")) ||
                                     cleanLatex.contains(QStringLiteral("\\vspace")) ||
                                     cleanLatex.contains(QStringLiteral("\\framebox")) ||
                                     cleanLatex.contains(QStringLiteral("\\makebox")) ||
                                     cleanLatex.contains(QStringLiteral("\\zeta")) ||
                                     cleanLatex.contains(QStringLiteral("\\varsigma")) ||
                                     cleanLatex.contains(QStringLiteral("\\varkappa")) ||
                                     cleanLatex.contains(QStringLiteral("\\mathfrak")) ||
                                     cleanLatex.contains(QStringLiteral("\\mathscr")) ||
                                     isEmptyMatrix;
        const bool isGarbageBox = isExoticGarbage;
        const bool has2DStruct = cleanLatex.contains(QStringLiteral("\\frac")) ||
                                 cleanLatex.contains(QStringLiteral("\\dfrac")) ||
                                 cleanLatex.contains(QStringLiteral("\\sqrt")) ||
                                 cleanLatex.contains(QStringLiteral("\\sum")) ||
                                 cleanLatex.contains(QStringLiteral("\\int")) ||
                                 cleanLatex.contains(QStringLiteral("\\prod")) ||
                                 cleanLatex.contains(QStringLiteral("\\lim")) ||
                                 cleanLatex.contains(QStringLiteral("\\begin")) ||
                                 cleanLatex.contains(QStringLiteral("\\cdot")) ||
                                 cleanLatex.contains(QStringLiteral("\\times")) ||
                                 cleanLatex.contains(QStringLiteral("\\div")) ||
                                 cleanLatex.contains(QLatin1Char('^')) ||
                                 cleanLatex.contains(QLatin1Char('_'));
        static const QRegularExpression reSuspiciousDigitLookalike(
            QStringLiteral("(?:\\\\(?:mathcal|beta|otimes|odot|zeta|partial|ell|gamma|sigma|varsigma|rho|theta|phi|chi)|[qgslISBoOzc\\(\\)\\[\\]\\|])"));
        const bool singleRowHeight = (box.height() <= 60.0);
        const bool isShortFlatBlock = (blockStrokes.size() <= 3 && !has2DStruct && cleanLatex.size() <= 6);
        const bool needsDigitRescue = !isGarbageBox && !has2DStruct && singleRowHeight &&
                                      (isShortFlatBlock || reSuspiciousDigitLookalike.match(cleanLatex).hasMatch());

        if (fallbackHtr && fallbackHtr->isReady() &&
            (cleanLatex.isEmpty() || isGarbageBox || (abortedByLoop && cleanLatex.size() <= 4) ||
             (needsDigitRescue && (blockStrokes.size() <= 4 || box.height() <= 48.0)))) {
            const auto lines = fallbackHtr->recognizeStrokes(blockStrokes);
            QString htNorm;
            float htConf = 0.0f;
            if (lines.size() == 1) {
                htNorm = lines.first().text.trimmed();
                htConf = lines.first().confidence;
            }
            if (cleanLatex.isEmpty() || isGarbageBox || (abortedByLoop && cleanLatex.size() <= 4)) {
                if (!htNorm.isEmpty() && htConf >= 0.42f) {
                    cleanLatex = MathLayout::normalizeLatex(htNorm);
                } else if (isGarbageBox) {
                    cleanLatex.clear();
                }
            } else if (needsDigitRescue && !htNorm.isEmpty() && htConf >= 0.78f) {
                static const QRegularExpression rePureArithDigits(QStringLiteral("^[0-9+\\-*/=.,()\\s]+$"));
                bool hasDigit = false;
                for (QChar ch : htNorm) {
                    if (ch.isDigit()) {
                        hasDigit = true;
                        break;
                    }
                }
                if (hasDigit && rePureArithDigits.match(htNorm).hasMatch()) {
                    // Preserve clean spacing around binary operators when rescuing multi-token arithmetic like "-4-9".
                    QString spaced;
                    spaced.reserve(htNorm.size() * 2);
                    for (int k = 0; k < htNorm.size(); ++k) {
                        const QChar ch = htNorm.at(k);
                        if (ch == QLatin1Char('+') || ch == QLatin1Char('=') || ch == QLatin1Char('-')) {
                            QChar prevNonWs;
                            for (int p = spaced.size() - 1; p >= 0; --p) {
                                if (!spaced.at(p).isSpace()) {
                                    prevNonWs = spaced.at(p);
                                    break;
                                }
                            }
                            const bool unary = (ch == QLatin1Char('-')) &&
                                               (prevNonWs.isNull() || prevNonWs == QLatin1Char('(') ||
                                                prevNonWs == QLatin1Char('=') || prevNonWs == QLatin1Char('+') ||
                                                prevNonWs == QLatin1Char('-'));
                            if (unary) {
                                spaced += ch;
                            } else {
                                if (!spaced.isEmpty() && !spaced.endsWith(QLatin1Char(' '))) spaced += QLatin1Char(' ');
                                spaced += ch;
                                spaced += QLatin1Char(' ');
                            }
                        } else {
                            spaced += ch;
                        }
                    }
                    cleanLatex = MathLayout::normalizeLatex(spaced);
                }
            }
        } else if (isGarbageBox) {
            cleanLatex.clear();
        }

        // Fallback for an isolated straight vertical '1' stroke when both neural models failed/returned vertical bar.
        if ((cleanLatex.isEmpty() || cleanLatex == QStringLiteral("|") || cleanLatex == QStringLiteral("I") ||
             cleanLatex == QStringLiteral("l")) &&
            blockStrokes.size() == 1 && blockStrokes[0].points.size() >= 2) {
            const auto& pts = blockStrokes[0].points;
            double sx0 = pts[0].x, sx1 = sx0, sy0 = pts[0].y, sy1 = sy0;
            for (const auto& p : pts) {
                sx0 = std::min(sx0, p.x);
                sx1 = std::max(sx1, p.x);
                sy0 = std::min(sy0, p.y);
                sy1 = std::max(sy1, p.y);
            }
            const double nW = sx1 - sx0;
            const double nH = sy1 - sy0;
            if (nH >= 10.0 && nW <= std::max(4.0, nH * 0.26) &&
                std::abs(pts.last().y - pts.first().y) >= nH * 0.78) {
                cleanLatex = QStringLiteral("1");
            }
        }
        if (!cleanLatex.isEmpty()) {
            RecognizedMath rm;
            rm.latex = cleanLatex;
            rm.bounds = box;
            rm.estimatedFontSize = estimateMathFontSize(cleanLatex, box);
            rm.strokeIds = std::move(ids);
            results.push_back(std::move(rm));
        }
    }
    return results;
}

}  // namespace judanotes
