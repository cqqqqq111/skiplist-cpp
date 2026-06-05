FROM ubuntu:22.04

RUN apt-get update && apt-get install -y --no-install-recommends \
    g++ make python3 python3-pip netcat-openbsd \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY . .

RUN make server
RUN pip3 install --no-cache-dir fastapi uvicorn

ENV KV_PORT=9736
ENV WEB_PORT=8080

EXPOSE 8080

CMD ["python3", "web/api_server.py"]
