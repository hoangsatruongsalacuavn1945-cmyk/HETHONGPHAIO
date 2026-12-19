FROM python:3.11-slim

WORKDIR /app

COPY requirements.txt /app/requirements.txt
RUN pip install --no-cache-dir -r requirements.txt

COPY . /app

RUN useradd -m -u 1000 usv \
    && mkdir -p /app/data /app/logs \
    && chown -R usv:usv /app

ENV GCS_BIND_HOST=0.0.0.0
ENV PORT=8080
ENV PYTHONUNBUFFERED=1
ENV GCS_CLOUD_ONLY=1

EXPOSE 8080
USER usv

HEALTHCHECK --interval=30s --timeout=5s --start-period=10s --retries=3 CMD python -c "import os, urllib.request; p = os.environ.get('PORT', '8080'); urllib.request.urlopen(f'http://127.0.0.1:{p}/api/health', timeout=3)" || exit 1

CMD ["python", "gcs_web_server.py", "--no-browser"]
