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
    toasts.push(ToastKind::Error, "Could not read the file", std::nullopt, 1.0f);
    REQUIRE(toasts.shown().size() == 1);
    CHECK(toasts.shown().back().remaining == 1.0f);
    toasts.push(ToastKind::Error, "Could not read the file");
    REQUIRE(toasts.shown().size() == 1);
    CHECK(toasts.shown().back().remaining == Toasts::ERROR_SECONDS);

    // The same words at a lower level, or other words, make another toast.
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

TEST("toasts count down only while not held, and go when spent or put away") {
    Toasts toasts;
    toasts.push(ToastKind::Info, "Saved", std::nullopt, 1.0f);
    toasts.push(ToastKind::Warning, "Slow", std::nullopt, 2.0f);

    toasts.setPaused(true);
    toasts.countDown(5.0f);
    REQUIRE(toasts.shown().size() == 2);
    CHECK(toasts.shown().front().remaining == 1.0f);

    toasts.setPaused(false);
    toasts.countDown(1.5f);
    REQUIRE(toasts.shown().size() == 1);
    CHECK(toasts.shown().front().message == "Slow");
    CHECK(toasts.shown().front().remaining == 0.5f);

    toasts.dismiss(0);
    CHECK(toasts.shown().empty());
}

TEST("a failure stays until it is put away, while a thing finished goes as a word does") {
    Toasts toasts;
    toasts.push(ToastKind::Error, "vkm build failed");
    toasts.push(ToastKind::Done, "Reloaded code");
    CHECK(toasts.shown().back().remaining == Toasts::INFO_SECONDS);

    toasts.countDown(600.0f);
    REQUIRE(toasts.shown().size() == 1);
    CHECK(toasts.shown().front().kind == ToastKind::Error);
    CHECK(toasts.shown().front().opens() == ConsoleView::Log);

    toasts.dismiss(0);
    CHECK(toasts.shown().empty());
}
