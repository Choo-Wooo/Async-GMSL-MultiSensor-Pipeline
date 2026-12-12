FROM python:3.11-slim-bookworm
WORKDIR /service
COPY server/requirements.txt server/
RUN pip install --no-cache-dir -r server/requirements.txt \
    && mkdir /data && chown 10001:10001 /data
COPY server/app/ server/app/
ENV PYTHONDONTWRITEBYTECODE=1 SV_DB_PATH=/data/status.sqlite3
USER 10001:10001
EXPOSE 8000
CMD ["uvicorn", "server.app.main:app", "--host", "0.0.0.0", "--port", "8000"]
