#include "BackendHardwareMonitor.hpp"
#include "BackendHardwarePolicy.hpp"
#include "BackendMaintenance.hpp"
#include "BackendPackCatalog.hpp"
#include "Logger.hpp"
#include <QPointer>

BackendHardwareMonitor::BackendHardwareMonitor(std::filesystem::path application)
    : application_(std::move(application)) {}
BackendHardwareMonitor::~BackendHardwareMonitor() { if (worker_.joinable()) worker_.join(); }

void BackendHardwareMonitor::start(std::function<void(BackendHardwareSupport)> offer)
{
    if (worker_.joinable()) return;
    const QPointer<BackendHardwareMonitor> self(this);
    worker_ = std::jthread([self, application = application_, offer = std::move(offer)] {
        try {
            const auto hardware = detect_backend_hardware();
            const BackendPackCatalog catalog(application);
            BackendMaintenance maintenance(application);
            const auto capabilities = BackendHardwarePolicy::supported(catalog, hardware).join(',');
            const bool useful = BackendHardwarePolicy::needs_attention(maintenance, catalog, hardware);
            if (auto logger = Logger::get_logger("core_logger")) logger->info("Local backend hardware supports: {}; management changes useful: {}.", capabilities.toStdString(), useful);
            if (!maintenance.observe_hardware(capabilities, useful) || !self) return;
            QMetaObject::invokeMethod(self, [self, hardware, offer] { if (self) offer(hardware); }, Qt::QueuedConnection);
        } catch (const std::exception& error) {
            if (auto logger = Logger::get_logger("core_logger")) logger->warn("Backend hardware management check failed: {}", error.what());
        }
    });
}
