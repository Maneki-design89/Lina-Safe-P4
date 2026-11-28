#include "balloon_presence.hpp"

#include <cmath>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char **argv)
{
    const bool nozzle_columns = (argc == 7 || argc == 8) && std::string(argv[6]) == "--nozzle";
    if (argc != 6 && !nozzle_columns) {
        std::cerr << "Usage: replay <timestamps> <nozzle-x> <nozzle-y> <bed-left> <bed-right> [--nozzle [cold-reference.bgr]]\n";
        return 2;
    }
    std::ifstream times(argv[1]);
    const lina::BalloonCalibration geometry{
        std::stoi(argv[2]), std::stoi(argv[3]), std::stoi(argv[4]), std::stoi(argv[5])
    };
    constexpr unsigned width = 640, height = 480, stride = width * 3;
    std::vector<uint8_t> pixels(stride * height);
    const lina::BalloonFrame frame{pixels.data(), pixels.size(), stride, width, height};
    lina::BalloonPresence native, restricted;
    bool calibrated = false;
    if (argc == 8) {
        if (geometry.bed_left != 0 || geometry.bed_right != 0) return 2;
        std::ifstream reference(argv[7], std::ios::binary);
        if (!reference.read(reinterpret_cast<char *>(pixels.data()), pixels.size()) ||
            reference.peek() != std::char_traits<char>::eof() ||
            !native.calibrate(frame, geometry)) return 4;
        const auto signature = native.nozzle_signature();
        calibrated = native.restore_nozzle(signature) && restricted.restore_nozzle(signature);
        if (!calibrated) return 4;
    }
    uint64_t sequence = 0;
    unsigned next_sample = 0;
    double seconds;
    std::cout << "time_ms,mode,present,area";
    if (nozzle_columns) std::cout << ",nozzle_found,nozzle_x,nozzle_y,nozzle_required,fill_diameter_grid,body_x,body_y,body_width,body_height";
    std::cout << '\n';
    const auto output = [&](uint64_t time_us, const char *mode, const lina::BalloonObservation &result) {
        std::cout << time_us / 1000 << ',' << mode << ',' << (result.state == lina::BalloonState::present)
                  << ',' << result.area;
        if (nozzle_columns) {
            const bool found = result.nozzle.state == lina::NozzleState::found;
            std::cout << ',' << found << ',' << (found ? result.nozzle.x : -1)
                      << ',' << (found ? result.nozzle.y : -1)
                      << ',' << (result.state == lina::BalloonState::nozzle_required)
                      << ',' << result.fill_diameter_grid << ',' << result.x << ',' << result.y
                      << ',' << result.width << ',' << result.height;
        }
        std::cout << '\n';
    };
    while (std::cin.read(reinterpret_cast<char *>(pixels.data()), pixels.size())) {
        if (!(times >> seconds) || seconds < 0) return 3;
        ++sequence;
        if (!calibrated && seconds >= 0.4) {
            if (!native.calibrate(frame, geometry) || !restricted.calibrate(frame, geometry)) return 4;
            calibrated = true;
            next_sample = static_cast<unsigned>(std::floor(seconds * 15)) + 1;
            continue;
        }
        if (!calibrated) continue;

        const auto time_us = static_cast<uint64_t>(std::llround(seconds * 1000000));
        const auto result = native.observe(frame, sequence, time_us);
        output(time_us, "native", result);

        if (seconds * 15 + 1e-7 >= next_sample) {
            const auto limited = restricted.observe(frame, sequence, time_us);
            output(time_us, "15", limited);
            next_sample = static_cast<unsigned>(std::floor(seconds * 15 + 1e-7)) + 1;
        }
    }
    return std::cin.eof() && std::cin.gcount() == 0 && calibrated && !(times >> seconds) ? 0 : 5;
}
