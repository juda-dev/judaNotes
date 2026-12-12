#include "ml/MathRecognizer.h"

#include "model/MathLayout.h"

#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <onnxruntime_cxx_api.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <vector>

namespace judanotes {

namespace {

constexpr int kModelInputSize = 384;
constexpr int kMaxDecodeSteps = 96;
constexpr int64_t kBosId = 1;
constexpr int64_t kEosId = 2;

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
            const bool closeSameRow = (vOverlap >= -10.0) && (dx <= 34.0);
            const bool stackedSameCol = (hOverlap >= -8.0) && (dy <= 26.0);
            if (closeSameRow || stackedSameCol || (dx <= 16.0 && dy <= 16.0)) {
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

    const double usable = kModelInputSize - 44.0;
    // Cap upscaling so tiny single digits/symbols aren't blown up into 340px thin boxes.
    const double scale = std::min({2.2, usable / std::max(8.0, box.width()), usable / std::max(8.0, box.height())});
    const double drawW = box.width() * scale;
    const double drawH = box.height() * scale;
    const double offX = 0.5 * (kModelInputSize - drawW) - box.left() * scale;
    const double offY = 0.5 * (kModelInputSize - drawH) - box.top() * scale;

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    const double strokePx = std::clamp(3.2, 2.2, 4.6);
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
    const double divisor = tall2D ? 2.35 : 1.35;
    return std::clamp(box.height() / divisor, 13.0, 32.0);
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
    for (auto it = vocabObj.constBegin(); it != vocabObj.constEnd(); ++it) {
        const int id = it.value().toInt();
        if (id >= 0 && id < m_impl->idToToken.size()) {
            m_impl->idToToken[id] = it.key();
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

QVector<RecognizedMath> MathRecognizer::recognizeStrokes(const QVector<Stroke>& strokes) {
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

        std::vector<int64_t> seq{kBosId};
        const char* dIn[] = {decIdsBytes.constData(), decEncBytes.constData()};
        const char* dOut[] = {decOutBytes.constData()};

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
            const int64_t nextId = std::max_element(lastLogits, lastLogits + V) - lastLogits;
            if (nextId == kEosId) {
                break;
            }
            seq.push_back(nextId);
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

        const QString cleanLatex = MathLayout::normalizeLatex(raw);
        const bool isGarbageBox = cleanLatex.contains(QStringLiteral("\\boxed")) ||
                                  cleanLatex.contains(QStringLiteral("\\fbox")) ||
                                  cleanLatex.contains(QStringLiteral("\\vphantom")) ||
                                  cleanLatex.contains(QStringLiteral("\\unitlength"));
        if (!cleanLatex.isEmpty() && !isGarbageBox) {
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
