// Camera image to landmarks: cropping, the neural networks (on the CPU, with the pictures in tests/data) and
// the worker that runs them.
#include "TestSupport.h"

#include "app/TrackingWorker.h"
#include "tracking/ImageCrop.h"
#include "tracking/LandmarkStage.h"
#include "tracking/TrackingPipeline.h"

#include <QElapsedTimer>
#include <QSignalSpy>
#include <QThread>
#include <QVideoFrame>
#include <QVideoFrameFormat>

#include <cmath>
#include <numbers>

#include <windows.h>

using namespace TestSupport;

namespace {

constexpr float kPi = std::numbers::pi_v<float>;

QImage photo(const char *name)
{
    const QImage image(dataFile(QString::fromLatin1(name)));
    if (image.isNull())
        qFatal("missing test picture %s", name);
    return image.convertToFormat(QImage::Format_RGB888);
}

RgbView viewOf(const QImage &image) { return {image.constBits(), image.width(), image.height(), image.bytesPerLine()}; }

QString model(const char *name) { return TrackingPipeline::defaultModelDirectory() + QLatin1Char('/') + QLatin1String(name); }

// Red, green, blue and white quarters: tells every flip and rotation apart.
QImage quarters(QImage::Format format = QImage::Format_RGB888)
{
    QImage image(64, 32, QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            image.setPixelColor(x, y, y < 16 ? (x < 32 ? Qt::red : Qt::green) : (x < 32 ? Qt::blue : Qt::white));
    return image.convertToFormat(format);
}

QVideoFrame cameraFrame(const QImage &image) { return QVideoFrame(image.convertToFormat(QImage::Format_RGB32)); }

// CPU time this process has used so far, on all its threads.
double cpuMs()
{
    FILETIME created, exited, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    auto ms = [](const FILETIME &t) { return static_cast<double>((quint64{t.dwHighDateTime} << 32) | t.dwLowDateTime) / 1.0e4; };
    return ms(kernel) + ms(user);
}

} // namespace

class TrackingTest : public QObject
{
    Q_OBJECT

private slots:
    void anglesAndRegions();
    void cropsWithRotationAndAveraging();
    void mapsLandmarksBack();
    void modelReportsWrongUse();
    void orientsCameraImages();
    void findsBodyFaceAndHands();
    void loadsEveryPoseModel_data();
    void loadsEveryPoseModel();
    void seatedModeFindsHandsWithoutABody();
    void keepsOneTrackPerHand();
    void switchesStagesOff();
    void findsNothingInAnEmptyPicture();
    void faceNeedsABody();
    void reportsMissingModels();
    void workerProcessesTheNewestFrame();
    void leavesTheCpuAloneOnAGpu();
};

void TrackingTest::anglesAndRegions()
{
    QVERIFY(std::abs(normalizeRadians(3.0f * kPi) + kPi) < 1.0e-4f);
    QCOMPARE(normalizeRadians(0.5f), 0.5f);
    QVERIFY(std::abs(rotationFromPoints(0, 0, 0, -10, kPi / 2)) < 1.0e-5f); // already points up
    QVERIFY(std::abs(rotationFromPoints(0, 0, 10, 0, kPi / 2) - kPi / 2) < 1.0e-5f);

    const Roi wide = letterboxRoi(200, 100);
    QCOMPARE(wide.width, 1.0f);
    QCOMPARE(wide.height, 2.0f);
    const Roi square = transformRoi({0.5f, 0.5f, 0.2f, 0.2f, 0.0f}, 200, 100, 2.0f, 2.0f, 0.5f, 0.0f, true);
    QVERIFY(std::abs(square.cx - 0.6f) < 1.0e-5f);
    QVERIFY(std::abs(square.width * 200 - 80.0f) < 1.0e-3f && std::abs(square.height * 100 - 80.0f) < 1.0e-3f);
    // Turned by 90 degrees, a shift to the region's right goes down in the image.
    const Roi turned = transformRoi({0.5f, 0.5f, 0.2f, 0.2f, kPi / 2}, 100, 100, 1.0f, 1.0f, 0.5f, 0.0f, false);
    QVERIFY(std::abs(turned.cx - 0.5f) < 1.0e-5f && std::abs(turned.cy - 0.6f) < 1.0e-5f);
}

void TrackingTest::cropsWithRotationAndAveraging()
{
    const QImage image = quarters();
    std::vector<float> tensor(4 * 4 * 3);
    auto pixel = [&](int x, int y) {
        const size_t i = static_cast<size_t>(y * 4 + x) * 3;
        return QVector3D(tensor[i], tensor[i + 1], tensor[i + 2]);
    };
    cropToTensor(viewOf(image), Roi(), 4, TensorRange::ZeroToOne, tensor.data());
    QCOMPARE(pixel(0, 0), QVector3D(1, 0, 0));
    QCOMPARE(pixel(3, 0), QVector3D(0, 1, 0));
    QCOMPARE(pixel(0, 3), QVector3D(0, 0, 1));
    cropToTensor(viewOf(image), Roi(), 4, TensorRange::MinusOneToOne, tensor.data(), 2);
    QVERIFY((pixel(0, 0) - QVector3D(1, -1, -1)).length() < 1.0e-5f);
    Roi turned;
    turned.rotation = kPi;
    cropToTensor(viewOf(image), turned, 4, TensorRange::ZeroToOne, tensor.data());
    QVERIFY((pixel(3, 3) - QVector3D(1, 0, 0)).length() < 1.0e-4f);
    Roi outside;
    outside.cx = 5.0f;
    cropToTensor(viewOf(image), outside, 4, TensorRange::ZeroToOne, tensor.data());
    for (float v : tensor)
        QCOMPARE(v, 0.0f);
}

void TrackingTest::mapsLandmarksBack()
{
    const Roi roi{0.4f, 0.6f, 0.2f, 0.4f, kPi / 2};
    const QPointF centre = projectToImage(roi, 0.5f, 0.5f, 200, 100);
    QVERIFY(std::abs(centre.x() - 0.4) < 1.0e-5 && std::abs(centre.y() - 0.6) < 1.0e-5);
    const std::array<float, 3> right{256.0f, 128.0f, 64.0f}; // the crop's right edge: the bottom in the image
    const Landmark l = projectLandmark(roi, right.data(), 256, 200, 100);
    QVERIFY(std::abs(l.x - 0.4f) < 1.0e-5f && std::abs(l.y - 0.8f) < 1.0e-5f);
    QVERIFY(std::abs(l.z - 0.05f) < 1.0e-6f);
    const std::array<float, 3> metres{1.0f, 0.0f, 0.5f};
    QVERIFY((worldFromRoi(roi, metres.data()) - QVector3D(0, 1, 0.5f)).length() < 1.0e-5f);
    QCOMPARE(sigmoid(0.0f), 0.5f);
}

void TrackingTest::modelReportsWrongUse()
{
    InferenceContext context;
    const std::unique_ptr<OnnxModel> blend = context.load(model("face_blendshapes.onnx"), ExecutionDevice::Cpu);
    QCOMPARE(blend->device(), ExecutionDevice::Cpu);
    std::vector<std::vector<float>> outputs;
    QString error;
    const std::vector<float> input(146 * 2, 0.5f);
    const std::array<int, 1> first{0};
    QVERIFY(blend->run(input, first, outputs, &error));
    QVERIFY(outputs[0].size() >= static_cast<size_t>(kFaceBlendshapeCount));
    QVERIFY(!blend->run(std::vector<float>(3), first, outputs, &error));
    QVERIFY(error.contains(QLatin1String("input size 3")));
    const std::array<int, 1> tooFar{blend->outputCount()};
    QVERIFY(!blend->run(input, tooFar, outputs, &error));
    QVERIFY(error.contains(QLatin1String("out of range")));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, context.load(QStringLiteral("no-such-model.onnx"), ExecutionDevice::Cpu));
}

void TrackingTest::orientsCameraImages()
{
    auto corner = [](const QImage &image) { return image.pixelColor(2, 2); };
    QVideoFrame frame = cameraFrame(quarters());
    QCOMPARE(corner(orientedImage(frame, ImageCorrection::None)), QColor(Qt::red));
    QCOMPARE(corner(orientedImage(frame, ImageCorrection::Rotate180)), QColor(Qt::white));
    QCOMPARE(corner(orientedImage(frame, ImageCorrection::FlipVertical)), QColor(Qt::blue));
    frame.setMirrored(true);
    QCOMPARE(corner(orientedImage(frame, ImageCorrection::None)), QColor(Qt::green));
    frame.setMirrored(false);
    frame.setRotation(QtVideo::Rotation::Clockwise90);
    const QImage turned = orientedImage(frame, ImageCorrection::None);
    QCOMPARE(turned.size(), QSize(32, 64));
    QCOMPARE(corner(turned), QColor(Qt::blue));
    QVERIFY(orientedImage(QVideoFrame(), ImageCorrection::None).isNull());
}

void TrackingTest::findsBodyFaceAndHands()
{
    TrackingPipeline pipeline(TrackingPipeline::defaultModelDirectory(), PoseModel::Full, ExecutionDevice::Cpu);
    QCOMPARE(pipeline.device(), ExecutionDevice::Cpu);
    const QImage image = photo("pose.jpg");
    TrackingFrame frame;
    for (int i = 1; i <= 3; ++i) // the later frames follow the earlier ones instead of searching again
        frame = pipeline.process(image, PipelineOptions(), i);
    QVERIFY2(frame.error.isEmpty(), qPrintable(frame.error));
    QCOMPARE(frame.frameIndex, 3);
    QCOMPARE(QSize(frame.width, frame.height), image.size());
    QVERIFY(frame.pose);
    const auto &body = frame.pose->image;
    QVERIFY(body[PoseIndex::Nose].y < body[PoseIndex::LeftHip].y);
    QVERIFY(body[PoseIndex::LeftHip].y < body[PoseIndex::LeftAnkle].y);
    for (const Landmark &l : body)
        QVERIFY(l.x > -0.2f && l.x < 1.2f && l.y > -0.2f && l.y < 1.2f);
    QVERIFY(frame.timings.totalMs > 0.0f);

    TrackingPipeline portrait(TrackingPipeline::defaultModelDirectory(), PoseModel::Lite, ExecutionDevice::Cpu);
    const QImage head = photo("portrait.jpg");
    for (int i = 1; i <= 2; ++i)
        frame = portrait.process(head, PipelineOptions(), i);
    QVERIFY(frame.face);
    QVERIFY(frame.face->score > 0.5f);
    const auto &points = frame.face->points;
    QVERIFY(points[10].y() < points[1].y() && points[1].y() < points[152].y()); // forehead, nose, chin
    QVERIFY(points[33].x() < points[263].x());                                  // the subject's right eye is on the left
    QVERIFY(frame.face->blendshapes);
    for (float score : *frame.face->blendshapes)
        QVERIFY(score >= 0.0f && score <= 1.0f);
}

void TrackingTest::loadsEveryPoseModel_data()
{
    QTest::addColumn<int>("poseModel");
    QTest::newRow("lite") << static_cast<int>(PoseModel::Lite);
    QTest::newRow("heavy") << static_cast<int>(PoseModel::Heavy);
}

void TrackingTest::loadsEveryPoseModel()
{
    QFETCH(int, poseModel);
    TrackingPipeline pipeline(TrackingPipeline::defaultModelDirectory(), static_cast<PoseModel>(poseModel), ExecutionDevice::Cpu);
    PipelineOptions bodyOnly;
    bodyOnly.hands = bodyOnly.face = false;
    const TrackingFrame frame = pipeline.process(photo("pose.jpg"), bodyOnly, 1);
    QVERIFY(frame.pose && frame.pose->score > 0.5f);
}

void TrackingTest::seatedModeFindsHandsWithoutABody()
{
    TrackingPipeline pipeline(TrackingPipeline::defaultModelDirectory(), PoseModel::Lite, ExecutionDevice::Cpu);
    PipelineOptions seated;
    seated.seatedHands = true;
    seated.face = false;
    const QImage image = photo("thumb_up.jpg");
    int found = 0;
    for (int i = 1; i <= 3; ++i) {
        const TrackingFrame frame = pipeline.process(image, seated, i);
        QVERIFY2(frame.error.isEmpty(), qPrintable(frame.error));
        QVERIFY(!(frame.leftHand && frame.rightHand)); // there is one hand in the picture
        if (const auto &hand = frame.leftHand ? frame.leftHand : frame.rightHand) {
            ++found;
            // Thumbs up: its tip is the highest point of the hand.
            for (const Landmark &l : hand->image)
                QVERIFY(l.y >= hand->image[4].y - 0.02f);
        }
    }
    QCOMPARE(found, 3);
}

void TrackingTest::keepsOneTrackPerHand()
{
    // Two right hands and nobody's body: only one of them can be the person's right hand.
    TrackingPipeline pipeline(TrackingPipeline::defaultModelDirectory(), PoseModel::Lite, ExecutionDevice::Cpu);
    PipelineOptions seated;
    seated.seatedHands = true;
    const QImage image = photo("right_hands.jpg");
    for (int i = 1; i <= 3; ++i) {
        const TrackingFrame frame = pipeline.process(image, seated, i);
        QVERIFY(frame.rightHand);
        QVERIFY(frame.rightHand->rightHandedness > 0.5f);
        if (frame.leftHand) {
            const auto &a = frame.leftHand->image[0], &b = frame.rightHand->image[0];
            QVERIFY(std::hypot(a.x - b.x, a.y - b.y) > 0.05f);
        }
    }
    // Moved elsewhere, the hands are found again.
    const QImage mirrored = image.flipped(Qt::Horizontal);
    TrackingFrame frame;
    for (int i = 4; i <= 6; ++i)
        frame = pipeline.process(mirrored, seated, i);
    QVERIFY(frame.leftHand);
}

void TrackingTest::switchesStagesOff()
{
    TrackingPipeline pipeline(TrackingPipeline::defaultModelDirectory(), PoseModel::Lite, ExecutionDevice::Cpu);
    PipelineOptions off;
    off.hands = off.face = false;
    const TrackingFrame frame = pipeline.process(photo("portrait.jpg"), off, 1);
    QVERIFY(!frame.face && !frame.leftHand && !frame.rightHand);
    QCOMPARE(frame.timings.faceMs, 0.0f);
    QCOMPARE(frame.timings.handsMs, 0.0f);
}

void TrackingTest::findsNothingInAnEmptyPicture()
{
    PipelineOptions seated;
    seated.seatedHands = true;
    QImage empty(640, 480, QImage::Format_RGB888);
    empty.fill(Qt::darkGray);
    // A person walks out of the picture: every track has to let go. One photo has the body and face, the other a hand.
    for (const char *name : {"portrait.jpg", "thumb_up.jpg"}) {
        TrackingPipeline pipeline(TrackingPipeline::defaultModelDirectory(), PoseModel::Lite, ExecutionDevice::Cpu);
        TrackingFrame frame = pipeline.process(photo(name), seated, 1);
        if (qstrcmp(name, "portrait.jpg") == 0)
            QVERIFY(frame.pose && frame.face);
        else
            QVERIFY(frame.leftHand || frame.rightHand);
        for (int i = 2; i <= 4; ++i)
            frame = pipeline.process(empty, seated, i);
        QVERIFY2(!frame.pose && !frame.face && !frame.leftHand && !frame.rightHand, name);
        QVERIFY(frame.error.isEmpty());
    }
}

void TrackingTest::faceNeedsABody()
{
    InferenceContext context;
    FaceTracker tracker(context, model("face_landmarks.onnx"), QString(), ExecutionDevice::Cpu);
    const QImage image = photo("portrait.jpg");
    QString error;
    QVERIFY(!tracker.process(viewOf(image), nullptr, &error));
    PoseResult hidden;
    for (Landmark &l : hidden.image)
        l.visibility = 0.0f;
    QVERIFY(!tracker.process(viewOf(image), &hidden, &error));
    PoseTracker pose(context, model("pose_detector.onnx"), model("pose_landmarks_lite.onnx"), ExecutionDevice::Cpu);
    const std::optional<PoseResult> body = pose.process(viewOf(image), &error);
    QVERIFY(body);
    const std::optional<FaceResult> face = tracker.process(viewOf(image), &*body, &error);
    QVERIFY(face);
    QVERIFY(!face->blendshapes); // that model was left out
    tracker.reset();
    QVERIFY(!tracker.process(viewOf(image), nullptr, &error));
}

void TrackingTest::reportsMissingModels()
{
    QTemporaryDir empty;
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, TrackingPipeline(empty.path(), PoseModel::Full, ExecutionDevice::Cpu));
    TrackingWorker worker(empty.path());
    QSignalSpy failed(&worker, &TrackingWorker::modelLoadFailed);
    worker.loadModels(PoseModel::Full, ExecutionDevice::Cpu);
    QCOMPARE(failed.size(), 1);
    QVERIFY(!failed[0][0].toString().isEmpty());
}

void TrackingTest::workerProcessesTheNewestFrame()
{
    TrackingWorker worker(TrackingPipeline::defaultModelDirectory());
    QSignalSpy loaded(&worker, &TrackingWorker::modelsLoaded);
    QSignalSpy processed(&worker, &TrackingWorker::frameProcessed);
    worker.submitFrame(cameraFrame(quarters())); // before the models are there: dropped
    QCoreApplication::processEvents();
    QCOMPARE(processed.size(), 0);
    worker.loadModels(PoseModel::Lite, ExecutionDevice::Cpu);
    QCOMPARE(loaded.size(), 1);
    QVERIFY(loaded[0][0].toString().startsWith(QLatin1String("CPU")));
    PipelineOptions bodyOnly;
    bodyOnly.hands = bodyOnly.face = false;
    worker.setOptions(bodyOnly);
    worker.setImageCorrection(ImageCorrection::Rotate180);
    // A burst of frames: only the last one is worth the work.
    QImage large(1280, 720, QImage::Format_RGB32);
    large.fill(Qt::black);
    for (int i = 0; i < 5; ++i)
        worker.submitFrame(cameraFrame(quarters()));
    worker.submitFrame(QVideoFrame(large));
    QTRY_COMPARE(processed.size(), 1);
    QCOMPARE(processed[0][0].value<QImage>().width(), 640); // the preview is scaled down
    const auto frame = processed[0][1].value<TrackingFrame>();
    QCOMPARE(QSize(frame.width, frame.height), QSize(1280, 720));
    QCOMPARE(frame.frameIndex, 1);
    worker.submitFrame(cameraFrame(quarters()));
    QTRY_COMPARE(processed.size(), 2);
    QCOMPARE(processed[1][0].value<QImage>().pixelColor(2, 2), QColor(Qt::white)); // corrected
}

// The networks run on the graphics card, and nothing may keep the CPU busy between two camera frames.
void TrackingTest::leavesTheCpuAloneOnAGpu()
{
    TrackingPipeline pipeline(TrackingPipeline::defaultModelDirectory(), PoseModel::Lite, ExecutionDevice::DirectML);
    if (pipeline.device() != ExecutionDevice::DirectML)
        QSKIP("no graphics card for DirectML");
    const QImage portrait = photo("portrait.jpg");
    PipelineOptions faceOnly;
    faceOnly.hands = false;
    constexpr int kWarmUp = 10;
    constexpr int kFrames = 45;
    constexpr int kFrameMs = 33;
    double cpuBefore = 0.0;
    QElapsedTimer clock;
    for (int i = 0; i < kWarmUp + kFrames; ++i) {
        if (i == kWarmUp) {
            cpuBefore = cpuMs();
            clock.start();
        }
        const TrackingFrame frame = pipeline.process(portrait, faceOnly, i + 1);
        QVERIFY(frame.face && frame.face->blendshapes);
        QThread::msleep(kFrameMs);
    }
    const double cores = (cpuMs() - cpuBefore) / static_cast<double>(clock.elapsed());
    QVERIFY2(cores < 1.5, qPrintable(QStringLiteral("tracking keeps %1 CPU cores busy").arg(cores)));
}

VMAB_TEST_MAIN(TrackingTest)
#include "tst_tracking.moc"
