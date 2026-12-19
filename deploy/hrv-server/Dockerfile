FROM python:3.12-slim

ENV PYTHONUNBUFFERED=1 \
    TZ=CST-8 \
    EXPORTS_DIR=/data/exports \
    HTML_PATH=/app/dashboard/index.html \
    EXPORT_PORT=8765 \
    DASHBOARD_PORT=8766

WORKDIR /app

COPY scripts/hrv_export_server.py /app/scripts/hrv_export_server.py
COPY scripts/hrv_dashboard.py /app/scripts/hrv_dashboard.py
COPY scripts/hrv_open_export.py /app/scripts/hrv_open_export.py
COPY dashboard/index.html /app/dashboard/index.html
COPY deploy/hrv-server/entrypoint.py /app/entrypoint.py

VOLUME ["/data/exports"]

EXPOSE 8765 8766

CMD ["python3", "/app/entrypoint.py"]
