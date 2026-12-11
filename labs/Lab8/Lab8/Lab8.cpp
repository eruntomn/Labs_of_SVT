#pragma execution_character_set("utf-8")
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#endif

struct Position {
    double x;
    double y;
};

constexpr std::size_t kSegments = 80;
constexpr std::size_t kReaderCount = 4;
constexpr double kTolerance = 1e-9;
constexpr double kStep = 4.0 / kSegments;
constexpr unsigned int kRandomSeed = 57;
constexpr int kTestSeconds = 30;
constexpr std::size_t kTotalThreads = kReaderCount + 1; // 4 читателя + 1 писатель

Position point_by_index(std::size_t index) {
    const double x = kStep * static_cast<double>(index);
    return { x, 4.0 * x - x * x };
}

class PositionStack {
public:
    struct StackNode {
        StackNode(const Position& point, std::size_t point_index, StackNode* below)
            : point(point), point_index(point_index), below(below) {
        }

        const Position point;
        const std::size_t point_index;
        StackNode* below;
    };

    class ReadScope {
    public:
        explicit ReadScope(PositionStack& owner, std::size_t thread_id)
            : owner_(owner), thread_id_(thread_id) {
            owner_.subscribers_[thread_id_].store(owner_.global_version_.load());
        }

        ~ReadScope() {
            // При выходе поток сбрасывает свою версию в максимум, 
            // показывая, что он больше не удерживает никакие узлы.
            owner_.subscribers_[thread_id_].store(UINT64_MAX);
        }

    private:
        PositionStack& owner_;
        std::size_t thread_id_;
    };

    ~PositionStack() {
        StackNode* node = top_.load();
        while (node != nullptr) {
            StackNode* below = node->below;
            delete node;
            node = below;
        }
        for (auto& item : retired_) {
            delete item.node;
        }
        retired_.clear();
    }

    void append(const Position& point, std::size_t point_index) {
        StackNode* observed_top = top_.load();
        StackNode* fresh_node = new StackNode(point, point_index, observed_top);

        do {
            fresh_node->below = observed_top;
        } while (!top_.compare_exchange_weak(observed_top, fresh_node));
    }

    bool remove() {
        StackNode* removed = top_.load();

        while (removed != nullptr &&
            !top_.compare_exchange_weak(removed, removed->below)) {
        }

        if (removed == nullptr) {
            return false;
        }

        uint64_t current_version = global_version_.fetch_add(1) + 1;

        retire(removed, current_version);
        return true;
    }

    const StackNode* current_top() const {
        return top_.load();
    }

    bool is_lock_free() const {
        return top_.is_lock_free();
    }

private:
    struct RetiredNode {
        StackNode* node;
        uint64_t version;
    };

    void retire(StackNode* node, uint64_t version) {
        retired_.push_back({ node, version });
        try_cleanup();
    }

    void try_cleanup() {
        uint64_t min_active_version = global_version_.load();

        for (std::size_t i = 0; i < kTotalThreads; ++i) {
            uint64_t sub_version = subscribers_[i].load();
            if (sub_version < min_active_version) {
                min_active_version = sub_version;
            }
        }
        auto it = retired_.begin();
        while (it != retired_.end()) {
            if (it->version < min_active_version) {
                delete it->node;
                it = retired_.erase(it);
            }
            else {
                ++it;
            }
        }
        std::atomic<StackNode*> top_{ nullptr };
        std::atomic<uint64_t> global_version_{ 1 };

        std::array<std::atomic<uint64_t>, kTotalThreads> subscribers_;

        std::vector<RetiredNode> retired_;
    };

    bool snapshot_is_valid(const PositionStack::StackNode* snapshot) {
        std::size_t expected_index = (snapshot != nullptr)
            ? snapshot->point_index
            : 0;

        for (const PositionStack::StackNode* node = snapshot;
            node != nullptr; node = node->below) {

            if (expected_index > kSegments || node->point_index != expected_index) {
                return false;
            }

            const double x = node->point.x;
            const double y = node->point.y;
            const double required_y = 4.0 * x - x * x;

            if (!std::isfinite(x) || !std::isfinite(y) ||
                x < -kTolerance || x > 4.0 + kTolerance ||
                y < -kTolerance || y > 4.0 + kTolerance) {
                return false;
            }

            if (std::abs(y - required_y) > kTolerance) {
                return false;
            }

            if (node->below != nullptr) {
                const double below_x = node->below->point.x;
                if (!std::isfinite(below_x) ||
                    std::abs((x - below_x) - kStep) > kTolerance) {
                    return false;
                }
            }

            if (expected_index > 0) {
                --expected_index;
            }
        }

        return true;
    }

    std::size_t process_working_set() {
#ifdef _WIN32
        PROCESS_MEMORY_COUNTERS info{};
        if (GetProcessMemoryInfo(GetCurrentProcess(), &info, sizeof(info))) {
            return info.WorkingSetSize;
        }
        return 0;
#else
        std::ifstream status("/proc/self/status");
        std::string field;
        while (status >> field) {
            if (field == "VmRSS:") {
                std::size_t kib = 0;
                status >> kib;
                return kib * 1024;
            }
            status.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
        }
        return 0;
#endif
    }

    int main() {
#ifdef _WIN32
        SetConsoleOutputCP(CP_UTF8); // Устанавливаем кодировку вывода UTF-8
#endif
        PositionStack stack;
        std::atomic<bool> finished{ false };
        std::array<unsigned long long, kReaderCount> checks{};
        std::array<unsigned long long, kReaderCount> failures{};
        unsigned long long published = 0;

        std::cout << std::boolalpha
            << "Лабораторная работа № 8\n"
            << "N = " << kSegments << ", h = " << kStep
            << ", eps = " << kTolerance << ", seed = " << kRandomSeed << '\n'
            << "Длительность: " << kTestSeconds << " с, читателей: "
            << kReaderCount << '\n'
            << "Атомарный указатель lock-free: " << stack.is_lock_free() << "\n\n";

        std::vector<std::thread> reader_threads;
        for (std::size_t reader = 0; reader < kReaderCount; ++reader) {
            reader_threads.emplace_back([&, reader]() {
                while (!finished.load()) {
                    PositionStack::ReadScope read_scope(stack, reader);
                    const auto* snapshot = stack.current_top();

                    ++checks[reader];
                    if (!snapshot_is_valid(snapshot)) {
                        ++failures[reader];
                    }
                }
                });
        }

        std::thread producer([&]() {
            std::mt19937 engine(kRandomSeed);
            std::uniform_int_distribution<int> additions(1, 10);
            std::uniform_int_distribution<int> removals(1, 6);

            while (!finished.load()) {
                const auto* top = stack.current_top();
                std::size_t index = top == nullptr ? 0 : top->point_index + 1;

                int count = additions(engine);
                for (int i = 0; i < count && !finished.load() && index <= kSegments; ++i) {
                    stack.append(point_by_index(index), index);
                    ++index;
                }

                count = removals(engine);
                for (int i = 0; i < count && !finished.load(); ++i) {
                    if (!stack.remove()) {
                        break;
                    }
                }

                ++published;
                std::this_thread::yield();
            }
            });

        unsigned long long memory_total = 0;
        std::size_t memory_peak = 0;
        std::size_t measurements = 0;
        const auto stop_time = std::chrono::steady_clock::now() +
            std::chrono::seconds(kTestSeconds);

        while (std::chrono::steady_clock::now() < stop_time) {
            const std::size_t current = process_working_set();
            if (current != 0) {
                memory_total += current;
                memory_peak = std::max(memory_peak, current);
                ++measurements;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }

        finished.store(true);
        producer.join();
        for (auto& thread : reader_threads) {
            thread.join();
        }

        std::cout << "Опубликовано версий: " << published << '\n';
        unsigned long long all_checks = 0;
        unsigned long long all_failures = 0;
        for (std::size_t reader = 0; reader < kReaderCount; ++reader) {
            std::cout << "Поток " << reader + 1 << ": проверок " << checks[reader]
                << ", ошибок " << failures[reader] << '\n';
                all_checks += checks[reader];
                all_failures += failures[reader];
        }

        const double average_mib = measurements == 0
            ? 0.0
            : static_cast<double>(memory_total) / measurements / 1048576.0;
        const double peak_mib = static_cast<double>(memory_peak) / 1048576.0;

        std::cout << "Всего снимков: " << all_checks << '\n'
            << "Нарушений консистентности: " << all_failures << '\n'
            << std::fixed << std::setprecision(2)
            << "Память средняя: " << average_mib << " МиБ ("
            << measurements << " замеров)\n"
            << "Память пиковая: " << peak_mib << " МиБ\n";

        return all_failures == 0 ? 0 : 2;
    }
