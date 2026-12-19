package vn.gasstation.integration.seenpro.station;

import org.junit.jupiter.api.Test;
import vn.gasstation.company.application.CompanyService;
import vn.gasstation.company.domain.Company;
import vn.gasstation.company.domain.CompanyStatus;
import vn.gasstation.integration.seenpro.client.LegacySystemUnavailableException;
import vn.gasstation.integration.seenpro.mapper.SeenProStationMapper;
import vn.gasstation.station.application.StationReferenceResolver.Found;
import vn.gasstation.station.application.StationReferenceResolver.NotFound;
import vn.gasstation.station.application.StationReferenceResolver.Unavailable;
import vn.gasstation.station.application.StationService;
import vn.gasstation.station.domain.Station;

import java.util.List;
import java.util.Optional;

import static org.assertj.core.api.Assertions.assertThat;
import static org.mockito.Mockito.*;

class SeenProStationReferenceResolverTest {
    private final SeenProStationReferenceRegistry registry = new SeenProStationReferenceRegistry();
    private final CompanyService companies = mock(CompanyService.class);
    private final StationService stations = mock(StationService.class);
    private final SeenProStationReferenceResolver resolver = new SeenProStationReferenceResolver(registry, companies, stations);
    private final Station toan = new Station(SeenProStationMapper.stationId("toanstore"), "c1", "toanstore", "CH Toan", null, null);

    /** Giống SeenProStationProvider thật: liệt kê trạm thì nạp registry. */
    private void seenProListsToanStore() {
        when(companies.findAll()).thenReturn(List.of(new Company("c1", "Cty", "cty", null, null, CompanyStatus.ACTIVE)));
        when(stations.findByCompanyId("c1")).thenAnswer(inv -> {
            registry.register(toan, "toanstore");
            return Optional.of(List.of(toan));
        });
    }

    @Test
    void findsByAccountOrIdAfterListingRealStations() {
        seenProListsToanStore();
        assertThat(resolver.lookup("toanstore")).isInstanceOfSatisfying(Found.class, f -> {
            assertThat(f.station().id()).isEqualTo(toan.id());
            assertThat(f.station().name()).isEqualTo("CH Toan");
            assertThat(f.station().verified()).isTrue();
        });
        assertThat(resolver.lookup(toan.id())).isInstanceOf(Found.class);
    }

    @Test
    void registryHitNeedsNoSeenProCall() {
        registry.register(toan, "toanstore");
        assertThat(resolver.lookup("toanstore")).isInstanceOf(Found.class);
        verifyNoInteractions(companies, stations);
    }

    @Test
    void unknownStationIsNotFoundWithCount() {
        seenProListsToanStore();
        assertThat(resolver.lookup("ghost")).isEqualTo(new NotFound(1));
        // UUID dựng từ tài khoản không có thật -> vẫn NotFound (không được coi là hợp lệ chỉ vì đúng định dạng)
        assertThat(resolver.lookup(SeenProStationMapper.stationId("ghost"))).isInstanceOf(NotFound.class);
    }

    @Test
    void expiredSessionIsUnavailableNotNotFound() {
        when(companies.findAll()).thenThrow(new LegacySystemUnavailableException("Phiên đăng nhập chưa được xác nhận"));
        assertThat(resolver.lookup("toanstore")).isInstanceOf(Unavailable.class);
    }

    @Test
    void deriveIsOfflineAndUnverified() {
        assertThat(resolver.derive("newstation").orElseThrow()).satisfies(s -> {
            assertThat(s.id()).isEqualTo(SeenProStationMapper.stationId("newstation"));
            assertThat(s.verified()).isFalse();
        });
        verifyNoInteractions(companies, stations);
    }
}
