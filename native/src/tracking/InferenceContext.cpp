#include "tracking/InferenceContext.h"

#include <onnxruntime_cxx_api.h>
#include <dml_provider_factory.h>

#include <QDebug>
#include <QThread>

#include <algorithm>
#include <numeric>
#include <stdexcept>

namespace {

// CPU fallback: half the logical cores (the camera, UI and solver need the rest), within sane bounds.
int defaultCpuThreads()
{
    constexpr int kMinThreads = 1;
    constexpr int kMaxThreads = 8;
    return std::clamp(QThread::idealThreadCount() / 2, kMinThreads, kMaxThreads);
}

Ort::Session createSession(Ort::Env &env, const QString &path, ExecutionDevice device, int cpuThreads)
{
    Ort::SessionOptions options;
    options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    if (device == ExecutionDevice::DirectML) {
        // Required by the DirectML execution provider.
        options.DisableMemPattern();
        options.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
        Ort::ThrowOnError(OrtSessionOptionsAppendExecutionProvider_DML(options, 0));
    } else {
        options.SetIntraOpNumThreads(cpuThreads > 0 ? cpuThreads : defaultCpuThreads());
    }
    const std::wstring widePath = path.toStdWString();
    return Ort::Session(env, widePath.c_str(), options);
}

} // namespace

OnnxModel::OnnxModel(Ort::Env &env, const QString &path, ExecutionDevice preferred, int cpuThreads)
{
    try {
        m_session = std::make_unique<Ort::Session>(createSession(env, path, preferred, cpuThreads));
        m_device = preferred;
    } catch (const Ort::Exception &e) {
        if (preferred == ExecutionDevice::Cpu)
            throw std::runtime_error(e.what());
        qWarning() << "DirectML unavailable for" << path << "- falling back to CPU:" << e.what();
        m_session = std::make_unique<Ort::Session>(createSession(env, path, ExecutionDevice::Cpu, cpuThreads));
        m_device = ExecutionDevice::Cpu;
    }

    Ort::AllocatorWithDefaultOptions allocator;
    if (m_session->GetInputCount() != 1)
        throw std::runtime_error("expected a single-input model: " + path.toStdString());
    m_inputName = m_session->GetInputNameAllocated(0, allocator).get();
    m_inputShape = m_session->GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
    for (auto &d : m_inputShape) {
        if (d < 0)
            d = 1; // batch
    }
    for (size_t i = 0; i < m_session->GetOutputCount(); ++i)
        m_outputNames.emplace_back(m_session->GetOutputNameAllocated(i, allocator).get());
}

OnnxModel::~OnnxModel() = default;

bool OnnxModel::run(std::span<const float> input, std::span<const int> outputIndices,
                    std::vector<std::vector<float>> &outputs, QString *error)
{
    const auto expected = std::accumulate(m_inputShape.begin(), m_inputShape.end(), std::int64_t{1},
                                          std::multiplies<>());
    if (static_cast<std::int64_t>(input.size()) != expected) {
        if (error)
            *error = QStringLiteral("input size %1 does not match model input %2").arg(input.size()).arg(expected);
        return false;
    }
    std::vector<const char *> names;
    names.reserve(outputIndices.size());
    for (int idx : outputIndices) {
        if (idx < 0 || idx >= outputCount()) {
            if (error)
                *error = QStringLiteral("output index %1 out of range").arg(idx);
            return false;
        }
        names.push_back(m_outputNames[static_cast<size_t>(idx)].c_str());
    }
    try {
        const auto memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        // ONNX Runtime does not modify input buffers; the API just lacks a const overload.
        Ort::Value tensor = Ort::Value::CreateTensor<float>(memory, const_cast<float *>(input.data()), input.size(),
                                                           m_inputShape.data(), m_inputShape.size());
        const char *inputName = m_inputName.c_str();
        auto results = m_session->Run(Ort::RunOptions{nullptr}, &inputName, &tensor, 1, names.data(), names.size());
        outputs.resize(results.size());
        for (size_t i = 0; i < results.size(); ++i) {
            const auto count = results[i].GetTensorTypeAndShapeInfo().GetElementCount();
            const float *data = results[i].GetTensorData<float>();
            outputs[i].assign(data, data + count);
        }
        return true;
    } catch (const Ort::Exception &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return false;
    }
}

InferenceContext::InferenceContext()
    : m_env(std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "VMagicAllBody"))
{
}

InferenceContext::~InferenceContext() = default;

std::unique_ptr<OnnxModel> InferenceContext::load(const QString &path, ExecutionDevice preferred, int cpuThreads)
{
    return std::make_unique<OnnxModel>(*m_env, path, preferred, cpuThreads);
}
