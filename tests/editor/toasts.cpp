// The short messages the editor shows the author.

#include <string>

#include "toasts.h"

#include "editor/desk.h"
#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a toast said again at once only shows longer, another is a toast of its own, and the oldest makes way, an error last") {
    Toasts toasts;
    toasts.push(ToastKind::Error, "Could not read the file");
    toasts.push(ToastKind::Error, "Could not read the file");
    REQUIRE(toasts.shown().size() == 1);
    CHECK(toasts.shown().back().remaining == Toasts::ERROR_SECONDS);

    // The same words at a lower level, or other words, make another toast.
    toasts.push(ToastKind::Warning, "Could not read the file");
    toasts.countDown(1.0f);
    toasts.push(ToastKind::Warning, "Could not read the file");
    toasts.push(ToastKind::Info, "Saved");
    REQUIRE(toasts.shown().size() == 3);
    CHECK(toasts.shown()[1].remaining == Toasts::WARNING_SECONDS);
    CHECK(toasts.shown()[2].remaining == Toasts::INFO_SECONDS);

    toasts.push(ToastKind::Info, "Built");
    REQUIRE(toasts.shown().size() == Toasts::MAX_SHOWN);
    CHECK(toasts.shown()[0].kind == ToastKind::Error);
    CHECK(toasts.shown()[1].message == "Saved");
    CHECK(toasts.shown()[2].message == "Built");

    toasts.push(ToastKind::Error, "Could not write the file");
    toasts.push(ToastKind::Error, "vkm build failed");
    toasts.push(ToastKind::Info, "Saved");
    REQUIRE(toasts.shown().size() == Toasts::MAX_SHOWN);
    CHECK(toasts.shown().back().message == "vkm build failed");
    toasts.push(ToastKind::Error, "The disk is full");
    CHECK(toasts.shown().front().message == "Could not write the file");
}

TEST("a toast goes once its time is up, which waits while it is held, and a failure only when put away") {
    Toasts toasts;
    toasts.push(ToastKind::Error, "vkm build failed");
    toasts.push(ToastKind::Done, "Reloaded code");
    toasts.push(ToastKind::Warning, "Slow");
    CHECK(toasts.shown()[1].remaining == Toasts::INFO_SECONDS);

    toasts.setPaused(true);
    toasts.countDown(600.0f);
    REQUIRE(toasts.shown().size() == 3);
    CHECK(toasts.shown().back().remaining == Toasts::WARNING_SECONDS);

    toasts.setPaused(false);
    toasts.countDown(1.0f);
    CHECK(toasts.shown().back().remaining == Toasts::WARNING_SECONDS - 1.0f);
    toasts.countDown(600.0f);
    REQUIRE(toasts.shown().size() == 1);
    CHECK(toasts.shown().front().kind == ToastKind::Error);
    CHECK(toasts.shown().front().opens() == ConsoleView::Log);

    toasts.dismiss(0);
    CHECK(toasts.shown().empty());
}

TEST("an error that an agent causes is told to each that worked then, goes by itself, and neither ends one of the person's nor takes its place") {
    Toasts toasts;
    toasts.push(ToastKind::Error, "Could not paste");
    std::string heard;
    toasts.repeatTo(&heard);
    toasts.push(ToastKind::Error, "Could not paste");
    for (const char* wrong : {"one", "two", "three"}) toasts.push(ToastKind::Error, wrong);
    toasts.repeatTo(nullptr);
    CHECK(heard == "Could not paste\none\ntwo\nthree\n");
    REQUIRE(toasts.shown().size() == Toasts::MAX_SHOWN);
    CHECK(toasts.shown().back().remaining == Toasts::WARNING_SECONDS);

    toasts.countDown(Toasts::WARNING_SECONDS);
    REQUIRE(toasts.shown().size() == 1);
    CHECK(toasts.shown().front().message == "Could not paste");

    // Two agents worked in the same frame, and each may have caused it.
    toasts.push(ToastKind::Error, "The scene has no camera");
    CHECK(toasts.collectNewErrors() == "The scene has no camera\n");
    CHECK(toasts.collectNewErrors() == "The scene has no camera\n");
    toasts.countDown(1.0f);
    CHECK(toasts.collectNewErrors().empty());
}
