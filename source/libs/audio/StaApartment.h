#ifndef STAAPARTMENT_H
#define STAAPARTMENT_H

// Keeps the calling thread in a single-threaded COM apartment on Windows; does nothing elsewhere. miniaudio puts the
// thread that opens a device in the multithreaded apartment unless it already has one, and the Windows file dialogs
// need a single-threaded one. Destroy it on the thread that made it.
class StaApartment {
public:
  StaApartment();
  ~StaApartment();

  StaApartment(const StaApartment&) = delete;
  StaApartment& operator=(const StaApartment&) = delete;

private:
  bool m_entered = false;
};

#endif  // STAAPARTMENT_H
