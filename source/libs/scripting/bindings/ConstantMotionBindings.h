#ifndef CONSTANTMOTIONBINDINGS_H
#define CONSTANTMOTIONBINDINGS_H

// ConstantMotion script bindings, with AudioSourceBindings' rules for a missing component and for replication.
// Every setter goes through the component's own setter, which refuses a non-finite number. repeat crosses as the
// number of a MotionRepeat, and one that names none is ignored.
//
// Add new fields at the end: the managed ConstantMotionBindings struct must keep the same order.
struct ConstantMotionBindings
{
  void(*getSpin)(const char* uuid, float* x, float* y, float* z);
  void(*setSpin)(const char* uuid, float x, float y, float z);
  void(*getVelocity)(const char* uuid, float* x, float* y, float* z);
  void(*setVelocity)(const char* uuid, float x, float y, float z);
  float(*getPeriod)(const char* uuid);
  void(*setPeriod)(const char* uuid, float period);
  int(*getRepeat)(const char* uuid);
  void(*setRepeat)(const char* uuid, int repeat);
  bool(*isMoving)(const char* uuid);
  bool(*has)(const char* uuid);
};

class ConstantMotionBindingsProvider {
public:
  [[nodiscard]] static ConstantMotionBindings getBindings();
};

#endif //CONSTANTMOTIONBINDINGS_H
