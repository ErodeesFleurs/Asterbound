export module star.test_wave;
import std;

export namespace Star {

inline constexpr std::array<unsigned char, 48> PCM_TEST_WAVE = {'R',  'I',  'F',  'F',  40,   0,   0,
                                                         0,    'W',  'A',  'V',  'E',  'f', 'm',
                                                         't',  ' ',  16,   0,    0,    0,   1,
                                                         0,    1,    0,    0x40, 0x1f, 0,   0,
                                                         0x80, 0x3e, 0,    0,    2,    0,   16,
                                                         0,    'd',  'a',  't',  'a',  4,   0,
                                                         0,    0,    0x34, 0x12, 0xfe, 0xff};

}  // namespace Star
