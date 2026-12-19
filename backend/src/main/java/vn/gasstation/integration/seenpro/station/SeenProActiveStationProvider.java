package vn.gasstation.integration.seenpro.station;

import org.springframework.boot.autoconfigure.condition.ConditionalOnProperty;
import org.springframework.stereotype.Component;
import vn.gasstation.integration.seenpro.session.SeenProSessionManager;
import vn.gasstation.station.application.ActiveStationProvider;

import java.util.Optional;

/** Trạm đang chọn = trạm đã kích hoạt trong phiên SeenPro (POST /api/v1/stations/{id}/select). */
@Component
@ConditionalOnProperty(name = "app.data-source", havingValue = "seenpro", matchIfMissing = true)
public class SeenProActiveStationProvider implements ActiveStationProvider {
    private final SeenProSessionManager sessions;

    public SeenProActiveStationProvider(SeenProSessionManager sessions) { this.sessions = sessions; }

    @Override
    public Optional<String> activeStationId() { return sessions.activeStationId(); }
}
