#include "signal_processing.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr float RADIANS_TO_DEGREES = 57.29578F;
// Нахил скасовується за меншого кута, ніж починається: на межі порога стан не «тремтить»
constexpr float HYSTERESIS_DEGREES = 10.0F;
// Нерухомий датчик показує близько 1 g; значно інше значення означає поштовх, а не нахил
constexpr float MIN_GRAVITY_G = 0.5F;
constexpr float MAX_GRAVITY_G = 1.5F;
}  // namespace

float Vector3::dot(const Vector3& other) const { return x * other.x + y * other.y + z * other.z; }

float Vector3::length() const { return std::sqrt(dot(*this)); }

float angleBetween(const Vector3& a, const Vector3& b) {
  const float lengths = a.length() * b.length();
  if (lengths <= 0) return 0;
  // Через похибку округлення відношення може трохи вийти за межі [-1; 1]
  const float cosine = std::clamp(a.dot(b) / lengths, -1.0F, 1.0F);
  return std::acos(cosine) * RADIANS_TO_DEGREES;
}

Vector3 LowPassFilter::update(const Vector3& sample, float periodMs, float timeConstantMs) {
  if (!initialized_) {
    value_ = sample;
    initialized_ = true;
    return value_;
  }
  const float alpha = periodMs / (timeConstantMs + periodMs);
  value_.x += alpha * (sample.x - value_.x);
  value_.y += alpha * (sample.y - value_.y);
  value_.z += alpha * (sample.z - value_.z);
  return value_;
}

bool Debouncer::update(bool raw, uint32_t nowMs, uint32_t holdMs) {
  if (raw != candidate_) {
    candidate_ = raw;
    candidateSinceMs_ = nowMs;
  }
  // Різниця беззнакових чисел правильна й після переповнення лічильника мілісекунд
  if (candidate_ == stable_ || nowMs - candidateSinceMs_ < holdMs) return false;
  stable_ = candidate_;
  return true;
}

void TiltDetector::setReference(const Vector3& gravity) {
  reference_ = gravity;
  filter_.reset();
}

bool TiltDetector::update(const Vector3& sample, uint32_t nowMs, float periodMs, const Parameters& parameters) {
  const float gravity = sample.length();
  if (gravity < MIN_GRAVITY_G || gravity > MAX_GRAVITY_G) return false;

  angle_ = angleBetween(filter_.update(sample, periodMs, parameters.filterMs), reference_);
  const float limit =
      tilted_.state() ? parameters.thresholdDegrees - HYSTERESIS_DEGREES : parameters.thresholdDegrees;
  return tilted_.update(angle_ >= limit, nowMs, parameters.holdMs) && tilted_.state();
}

Calibrator::Status Calibrator::add(const Vector3& sample) {
  // Алгоритм Велфорда: середнє й розсіювання обчислюються без зберігання всіх вимірів
  ++count_;
  const Vector3 before{sample.x - mean_.x, sample.y - mean_.y, sample.z - mean_.z};
  mean_.x += before.x / count_;
  mean_.y += before.y / count_;
  mean_.z += before.z / count_;
  const Vector3 after{sample.x - mean_.x, sample.y - mean_.y, sample.z - mean_.z};
  squaredDistance_ += before.dot(after);

  if (count_ < SAMPLES) return Status::Collecting;
  const bool stable = deviation() <= MAX_DEVIATION_G && mean_.length() >= MIN_GRAVITY_G;
  return stable ? Status::Ready : Status::Unstable;
}

float Calibrator::deviation() const { return count_ == 0 ? 0 : std::sqrt(squaredDistance_ / count_); }
