package vn.gasstation.integration.seenpro.station;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.boot.autoconfigure.condition.ConditionalOnProperty;
import org.springframework.stereotype.Component;
import vn.gasstation.company.application.CompanyService;
import vn.gasstation.integration.seenpro.mapper.SeenProStationMapper;
import vn.gasstation.station.application.StationReferenceResolver;
import vn.gasstation.station.application.StationService;

import java.util.Optional;
import java.util.UUID;

/**
 * Nhận Station.id (UUID) hoặc tài khoản trạm SeenPro (= Station.code).
 *
 * <p>lookup: tra registry (trạm đã từng liệt kê); chưa có thì liệt kê lại toàn bộ công ty -> trạm qua
 * CompanyService/StationService (cache Caffeine; SeenProStationProvider tự nạp registry) rồi tra lại.
 * Cần phiên SeenPro còn hiệu lực — không có thì trả Unavailable, không đoán.
 */
@Component
@ConditionalOnProperty(name = "app.data-source", havingValue = "seenpro", matchIfMissing = true)
public class SeenProStationReferenceResolver implements StationReferenceResolver {
    private static final Logger log = LoggerFactory.getLogger(SeenProStationReferenceResolver.class);
    private final SeenProStationReferenceRegistry registry;
    private final CompanyService companies;
    private final StationService stations;

    public SeenProStationReferenceResolver(SeenProStationReferenceRegistry registry, CompanyService companies,
                                           StationService stations) {
        this.registry = registry;
        this.companies = companies;
        this.stations = stations;
    }

    @Override
    public Lookup lookup(String idOrCode) {
        if (idOrCode == null || idOrCode.isBlank()) return new NotFound(0);
        String value = idOrCode.trim();
        var hit = known(value);
        if (hit.isPresent()) return new Found(hit.get());
        int checked = 0;
        try {
            for (var company : companies.findAll()) {
                checked += stations.findByCompanyId(company.id()).map(java.util.List::size).orElse(0);
            }
        } catch (RuntimeException e) {
            log.warn("[BUSINESS] event=station.lookup.unavailable ref={} cause={}", value, e.getClass().getSimpleName());
            return new Unavailable(e.getMessage() == null ? e.getClass().getSimpleName() : e.getMessage());
        }
        return known(value).<Lookup>map(Found::new).orElse(new NotFound(checked));
    }

    @Override
    public Optional<StationIdentity> derive(String idOrCode) {
        if (idOrCode == null || idOrCode.isBlank()) return Optional.empty();
        String value = idOrCode.trim();
        if (isUuid(value)) return Optional.of(new StationIdentity(value.toLowerCase(), null, null, false));
        return Optional.of(new StationIdentity(SeenProStationMapper.stationId(value), value, null, false));
    }

    private Optional<StationIdentity> known(String value) {
        return registry.resolve(value).or(() -> registry.findByAccount(value))
            .map(r -> new StationIdentity(r.station().id(), r.legacyAccount(), r.station().name(), true));
    }

    private static boolean isUuid(String value) {
        try {
            return UUID.fromString(value).toString().equalsIgnoreCase(value);
        } catch (IllegalArgumentException e) {
            return false;
        }
    }
}
