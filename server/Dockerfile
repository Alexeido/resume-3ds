FROM python:3.13-slim
RUN apt-get update && apt-get install -y --no-install-recommends tzdata && rm -rf /var/lib/apt/lists/*
RUN useradd -u 1000 -m savesync && mkdir /data && chown savesync /data
COPY savesync_server.py qr.py consoles.json texts.json logo.svg /app/
USER savesync
ENV SAVESYNC_DATA=/data PYTHONUNBUFFERED=1
VOLUME /data
EXPOSE 8380 8381
ENTRYPOINT ["python3", "/app/savesync_server.py"]
CMD ["serve", "--tunnel-port", "8381"]
